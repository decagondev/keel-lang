// Unit tests for the VC generator (KEEL-036): which obligations a loop and a recursive call make,
// how many, and where. Whether each one proves is the corpus's job (tests/proofs/).
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"
#include "keel/vc.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>

namespace {

struct Generated {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    keel::hir::Module hir;
    std::unique_ptr<keel::vc::Obligations> out;
};

std::unique_ptr<Generated> generate(const std::string& src) {
    auto p = std::make_unique<Generated>();
    const keel::FileId f = p->sm.add("m.kl", src);
    const auto tokens = keel::lex::lex(f, p->sm.text(f), p->names, p->sink);
    const auto& m = keel::parse::parse(f, tokens, p->names, p->arena, p->sink);
    const auto r = keel::resolve::resolve(m, p->names, p->sink);
    auto t = keel::types::check(m, r, p->names, p->sink);
    REQUIRE(p->sink.reported().empty());
    p->hir = keel::types::lower(m, r, p->names, t);
    p->out = keel::vc::generate(p->hir, p->names);
    return p;
}

std::size_t count(const Generated& g, keel::vc::Kind k) {
    return static_cast<std::size_t>(std::count_if(g.out->items.begin(), g.out->items.end(),
                                                  [&](const auto& o) { return o.kind == k; }));
}

// The line of each obligation of kind `k`, in order.
std::vector<std::uint32_t> lines(const Generated& g, keel::vc::Kind k) {
    std::vector<std::uint32_t> out;
    for (const auto& o : g.out->items) {
        if (o.kind == k) {
            out.push_back(g.sm.line_col(o.span.file, o.span.lo).line);
        }
    }
    return out;
}

// The quantifier a source `forall`/`exists` became (its bound variables are named `%q...`), from
// the assumptions of the function's obligations.
keel::logic::Term source_quantifier(const Generated& g) {
    for (const auto& o : g.out->items) {
        for (const keel::logic::Term a : o.query.assumptions) {
            std::vector<keel::logic::Term> todo{a};
            while (!todo.empty()) {
                const keel::logic::Term t = todo.back();
                todo.pop_back();
                const bool quant =
                    t->op == keel::logic::Op::Forall || t->op == keel::logic::Op::Exists;
                if (quant && t->binders[0].name.starts_with("%q")) {
                    return t;
                }
                todo.insert(todo.end(), t->kids.begin(), t->kids.end());
            }
        }
    }
    return nullptr;
}

// The name of the handle a trigger `%at(h, ...)` reads.
std::string read_of(keel::logic::Term trigger) {
    return trigger->op == keel::logic::Op::App ? trigger->kids[0]->name : "";
}

constexpr const char* kLoop = "fn f(n: u32) -> u32 {\n"    // 1
                              "    var i: u32 = 0\n"       // 2
                              "    while i < n\n"          // 3
                              "        invariant i <= n\n" // 4
                              "        decreases n - i\n"  // 5
                              "    {\n"                    // 6
                              "        if i == 3 {\n"      // 7
                              "            i += 2\n"       // 8
                              "            continue\n"     // 9
                              "        }\n"                // 10
                              "        i += 1\n"           // 11
                              "    }\n"                    // 12
                              "    i\n"                    // 13
                              "}\n";

} // namespace

TEST_CASE("a loop: the invariant once on entry, and kept and measured at each iteration's end") {
    using keel::vc::Kind;
    const auto g = generate(kLoop);
    CHECK(lines(*g, Kind::InvariantEntry) == std::vector<std::uint32_t>{4});
    // two ends of an iteration: the `continue` and the end of the body
    CHECK(lines(*g, Kind::InvariantKept) == std::vector<std::uint32_t>{4, 4});
    CHECK(lines(*g, Kind::Termination) == std::vector<std::uint32_t>{5, 5});
    CHECK(count(*g, Kind::Unsupported) == 0);
    for (const auto& o : g->out->items) {
        if (o.kind == Kind::InvariantKept || o.kind == Kind::InvariantEntry) {
            REQUIRE(o.related.has_value()); // the loop, labelled
            CHECK(o.related_label == "this loop");
        }
    }
}

TEST_CASE("a while with no decreases is one V0007 at the loop, with no counterexample") {
    using keel::vc::Kind;
    const auto g = generate("fn f(n: u32) {\n    var i: u32 = 0\n    while i < n {\n"
                            "        i += 1\n    }\n}\n");
    CHECK(lines(*g, Kind::Termination) == std::vector<std::uint32_t>{3});
    const auto it = std::find_if(g->out->items.begin(), g->out->items.end(),
                                 [](const auto& o) { return o.kind == Kind::Termination; });
    REQUIRE(it != g->out->items.end());
    CHECK(it->vars.empty());
    CHECK(it->detail == "this `while` has no `decreases`");
}

TEST_CASE("recursion: one termination obligation per call written, none inside an expansion") {
    using keel::vc::Kind;
    // tri's own body has one recursive call: one obligation. Its expansion (from tri's own run,
    // and from calls's call) must not add more: those calls are not the caller's own.
    const auto g = generate("spec fn tri(n: nat) -> nat\n    decreases n\n"
                            "= if n == 0 { 0 } else { n + tri(n - 1) }\n"
                            "fn calls(n: u32) -> u32\n    ensures tri(n) >= 0\n= n\n");
    CHECK(lines(*g, Kind::Termination) == std::vector<std::uint32_t>{3});
}

TEST_CASE("recursion: only calls within a cycle are checked, and a missing measure is named") {
    using keel::vc::Kind;
    const auto g = generate("fn leaf(n: u64) -> u64 = n\n"
                            "fn a(n: u64) -> u64 = if n == 0 { leaf(n) } else { b(n - 1) }\n"
                            "fn b(n: u64) -> u64\n    decreases n\n= a(n)\n");
    // leaf is not in the cycle: no obligation. a -> b and b -> a are, and a has no measure.
    const auto t = lines(*g, Kind::Termination);
    CHECK(t == std::vector<std::uint32_t>{2, 5});
    for (const auto& o : g->out->items) {
        if (o.kind == Kind::Termination) {
            CHECK(o.detail == "`a` is recursive and has no `decreases`");
        }
    }
}

TEST_CASE("triggers: the smallest read mentioning the bound variable, as one pattern") {
    // a[i - 1] and a[i] both qualify; one is chosen, not both (a multi-pattern needs every term)
    const auto g = generate("fn f(a: &[u32])\n    requires forall i in 1..a.len: a[i - 1] <= a[i]\n"
                            "{\n    assert a.len >= 0\n}\n");
    const keel::logic::Term q = source_quantifier(*g);
    REQUIRE(q != nullptr);
    REQUIRE(q->kids.size() == 2); // the body, then one trigger
    CHECK(q->kids[1]->op == keel::logic::Op::App);
    CHECK(q->kids[1]->name == "%at");
}

TEST_CASE("triggers: @trigger is used as written") {
    const auto g = generate("fn f(a: &[u32], b: &[u32])\n"
                            "    requires forall i in 0..a.len @trigger(b[i]): a[i] == b[i]\n"
                            "{\n    assert a.len >= 0\n}\n");
    const keel::logic::Term q = source_quantifier(*g);
    REQUIRE(q != nullptr);
    REQUIRE(q->kids.size() == 2);
    CHECK(read_of(q->kids[1]) == "b");
}

TEST_CASE("triggers: no single read covers two variables, so a multi-pattern covers them") {
    const auto g =
        generate("fn f(a: &[u32])\n"
                 "    requires forall (i: usize, j: usize): i < j && j < a.len ==> a[i] <= a[j]\n"
                 "{\n    assert a.len >= 0\n}\n");
    const keel::logic::Term q = source_quantifier(*g);
    REQUIRE(q != nullptr);
    CHECK(q->kids.size() == 3); // the body, then a[i] and a[j] as one multi-pattern
}

TEST_CASE("triggers: of two reads that both qualify, the smaller (the inner one)") {
    // a[b[i]] and b[i] both mention i: b[i] fires whenever b[k] appears, a[b[i]] only with a[b[k]]
    const auto g = generate("fn f(a: &[u32], b: &[usize])\n"
                            "    requires forall i in 0..b.len: a[b[i]] > 0\n"
                            "{\n    assert a.len >= 0\n}\n");
    const keel::logic::Term q = source_quantifier(*g);
    REQUIRE(q != nullptr);
    REQUIRE(q->kids.size() == 2);
    CHECK(read_of(q->kids[1]) == "b");
}
