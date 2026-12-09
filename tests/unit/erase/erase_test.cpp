// Unit tests for the eraser (KEEL-052): what goes, what stays, and the residue check.
#include "keel/erase.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>

namespace {

struct Lowered {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    keel::hir::Module hir;
};

std::unique_ptr<Lowered> lower(const std::string& src) {
    auto p = std::make_unique<Lowered>();
    const keel::FileId f = p->sm.add("e.kl", src);
    const auto tokens = keel::lex::lex(f, p->sm.text(f), p->names, p->sink);
    const auto& m = keel::parse::parse(f, tokens, p->names, p->arena, p->sink);
    const auto r = keel::resolve::resolve(m, p->names, p->sink);
    auto t = keel::types::check(m, r, p->names, p->sink);
    REQUIRE(p->sink.reported().empty());
    p->hir = keel::types::lower(m, r, p->names, t);
    return p;
}

// The asserts left in a module, each checked to be exec code (statement and condition).
std::size_t exec_asserts(const keel::hir::Module& m) {
    std::size_t n = 0;
    for (const keel::hir::Stmt& s : m.stmts) {
        if (s.kind == keel::hir::StmtKind::Assert) {
            ++n;
            CHECK(s.mode == keel::hir::Mode::Exec);
            CHECK(s.value->mode == keel::hir::Mode::Exec);
        }
    }
    return n;
}

} // namespace

TEST_CASE("erase drops spec fns, lemmas, contracts, asserts, ghost lets and lemma calls") {
    const auto p =
        lower("spec fn sq(x: int) -> int = x * x\n\n"
              "lemma pos(x: int)\n    ensures sq(x) >= 0\n{\n}\n\n"
              "fn f(x: u8) -> u8\n    requires x < 10\n    ensures result == x + 1\n{\n"
              "    pos(x)\n    ghost let g = sq(x)\n    assert g >= 0\n    let y = x + 1\n"
              "    y\n}\n");
    const keel::hir::Module e = keel::erase::erase(p->hir);
    REQUIRE(e.functions.size() == 1); // only the exec fn
    const keel::hir::Function& f = e.functions[0];
    CHECK(f.requires_.empty());
    CHECK(f.ensures.empty());
    REQUIRE(f.body != nullptr);
    REQUIRE(f.body->stmts.size() == 1); // only `let y = x + 1`
    CHECK(f.body->stmts[0]->kind == keel::hir::StmtKind::Let);
    CHECK(keel::erase::residue(e).empty());
    CHECK(keel::hir::validate(e).empty());
    const std::string dump = keel::hir::dump(e, p->names);
    CHECK(dump.find("assert") == std::string::npos);
    CHECK(dump.find("ghost") == std::string::npos);
    CHECK(dump.find("spec") == std::string::npos);
}

TEST_CASE("residue finds what erasure would have removed") {
    const auto p = lower("spec fn sq(x: int) -> int = x * x\n\n"
                         "fn f(x: u8) -> u8\n    requires x < 10\n{\n    assert x < 10\n"
                         "    ghost let g = sq(x)\n    x\n}\n");
    const auto problems = keel::erase::residue(p->hir); // the unerased module
    const auto has = [&](const std::string& what) {
        return std::any_of(problems.begin(), problems.end(),
                           [&](const std::string& s) { return s.find(what) != std::string::npos; });
    };
    CHECK(has("a spec function remains"));
    CHECK(has("a contract remains"));
    CHECK(has("an assert remains"));
    CHECK(has("a spec expression remains"));
    CHECK(has("a ghost let remains"));
}

TEST_CASE("erasure keeps exec code exactly: the dump of an exec-only program is unchanged") {
    const auto p = lower("fn g(a: u32, b: u32) -> u32 {\n    if a < b {\n        return b\n    }\n"
                         "    a +% b\n}\n");
    const keel::hir::Module e = keel::erase::erase(p->hir);
    CHECK(keel::hir::dump(e, p->names) == keel::hir::dump(p->hir, p->names));
}

TEST_CASE("--paranoid keeps the asserts C computes exactly, as exec code (KEEL-059)") {
    const auto p = lower("const MAX: u8 = 9\n\nspec fn sq(x: int) -> int = x * x\n\n"
                         "struct P {\n    v: u8\n}\n\n"
                         "fn f(x: u8, b: bool, a: [u8; 2], p: P, q: P) {\n"
                         "    ghost let g: u8 = x\n"
                         "    assert x < MAX && !(x == 3) || b\n" // kept
                         "    assert a.len == 2\n"                // kept
                         "    assert x + 1 > 0\n"                 // arithmetic: mathematical
                         "    assert a[0] <= 255\n"               // indexing
                         "    assert sq(x) >= 0\n"                // a spec call
                         "    assert b ==> b\n"                   // spec-only operator
                         "    assert forall i in 0..2: a[i] <= 255\n"
                         "    assert p == q\n" // struct equality: no C
                         "    assert g < 3\n"  // a ghost local is erased
                         "}\n");
    const keel::hir::Module plain = keel::erase::erase(p->hir);
    const keel::hir::Module kept = keel::erase::erase(p->hir, {.paranoid = true, .tests = false});
    CHECK(exec_asserts(kept) == 2);
    CHECK(exec_asserts(plain) == 0);
    CHECK(keel::erase::residue(kept, {.paranoid = true, .tests = false}).empty());
    // Before erasure, the asserts that cannot run are residue even with --paranoid: 7 of them.
    const auto before = keel::erase::residue(p->hir, {.paranoid = true, .tests = false});
    CHECK(std::count(before.begin(), before.end(), "fn 1: an assert remains") == 7);
    CHECK(keel::erase::residue(kept) ==
          std::vector<std::string>{"fn 0: an assert remains", "fn 0: an assert remains"});
}
