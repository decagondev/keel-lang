// Unit tests for keel_resolve (KEEL-020): each rule of keel-modules(7) NAMES IN A MODULE.
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using V = std::vector<std::string>;
using keel::resolve::DefKind;

struct Resolved {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const keel::ast::Module* module = nullptr;
    keel::resolve::Resolution r;
    keel::FileId file;
};

std::unique_ptr<Resolved> run(std::string_view src) {
    auto p = std::make_unique<Resolved>();
    p->file = p->sm.add("t.kl", std::string(src));
    const auto tokens = keel::lex::lex(p->file, p->sm.text(p->file), p->names, p->sink);
    p->module = &keel::parse::parse(p->file, tokens, p->names, p->arena, p->sink);
    p->r = keel::resolve::resolve(*p->module, p->names, p->sink);
    return p;
}

// "CODE line:col message" for each diagnostic from the resolver (N and W codes).
V diags(std::string_view src) {
    const auto p = run(src);
    V out;
    for (const auto& d : p->sink.sorted()) {
        const std::string code(keel::code_name(d.code));
        if (code[0] != 'N' && code[0] != 'W') {
            continue;
        }
        const auto at = p->sm.line_col(p->file, d.primary->lo);
        out.push_back(code + " " + std::to_string(at.line) + ":" + std::to_string(at.col) + " " +
                      d.message);
    }
    return out;
}

std::string help(std::string_view src) {
    const auto p = run(src);
    for (const auto& d : p->sink.sorted()) {
        if (d.code == keel::Code::N0001) {
            return d.help.value_or("");
        }
    }
    return "<no N0001>";
}

// "name->kind" for every use, in source order; "name->deferred" for a bare variant.
V uses(std::string_view src) {
    const auto p = run(src);
    std::vector<const keel::resolve::Use*> us;
    for (const auto& [node, u] : p->r.uses) {
        us.push_back(&u);
    }
    std::sort(us.begin(), us.end(), [](auto* a, auto* b) { return a->span.lo < b->span.lo; });
    V out;
    for (const auto* u : us) {
        const std::string name(p->sm.text(p->file).substr(u->span.lo, u->span.len()));
        out.push_back(name + "->" +
                      (u->deferred
                           ? "deferred"
                           : std::string(keel::resolve::kind_name(p->r.defs[u->def].kind))));
    }
    return out;
}

// "name->line:col" of the definition each use reaches, in source order (built-ins:
// "name->builtin").
V targets(std::string_view src) {
    const auto p = run(src);
    std::vector<const keel::resolve::Use*> us;
    for (const auto& [node, u] : p->r.uses) {
        us.push_back(&u);
    }
    std::sort(us.begin(), us.end(), [](auto* a, auto* b) { return a->span.lo < b->span.lo; });
    V out;
    for (const auto* u : us) {
        const std::string name(p->sm.text(p->file).substr(u->span.lo, u->span.len()));
        const auto& d = p->r.defs[u->def];
        if (d.span.hi == d.span.lo) {
            out.push_back(name + "->builtin");
            continue;
        }
        const auto at = p->sm.line_col(p->file, d.span.lo);
        out.push_back(name + "->" + std::to_string(at.line) + ":" + std::to_string(at.col));
    }
    return out;
}

} // namespace

TEST_CASE("shadowing: the innermost block wins, and in one block the latest let wins") {
    CHECK(
        targets("fn f() {\n    let a = 1\n    {\n        let a = 2\n        a\n    }\n    a\n}") ==
        V{"a->4:13", "a->2:9"});
    CHECK(targets("fn f() {\n    let a = 1\n    let a = a\n    a\n}") == V{"a->2:9", "a->3:9"});
    CHECK(targets("fn f(a: u32) = forall a in 0..a: a") ==
          V{"u32->builtin", "a->1:6",
            "a->1:23"}); // the range sees the parameter, the body the variable
}

TEST_CASE("lookup order: locals, then parameters, then items, then the prelude") {
    CHECK(uses("fn g() = 1\nfn f(x: u32) = { let g = x\n g }") ==
          V{"u32->builtin type", "x->param", "g->local"});
    CHECK(uses("fn f() = g()\nfn g() = 1") == V{"g->fn"}); // items in any order
    CHECK(uses("fn f(Some: u32) = Some") == V{"u32->builtin type", "Some->param"});
    CHECK(uses("fn f() = None") == V{"None->variant"});
}

TEST_CASE("a local is visible from the next statement, and blocks end its scope") {
    CHECK(diags("fn f() {\n    let a = a\n}") == V{"N0001 2:13 unknown name `a`"});
    CHECK(diags("fn f() {\n    { let a = 1 }\n    a\n}") == V{"N0001 3:5 unknown name `a`"});
    CHECK(diags("fn f() {\n    let a = 1\n    let a = a + 1\n    a\n}").empty()); // shadowing
}

TEST_CASE("for and quantifier variables: not in their own range, in the body and clauses") {
    CHECK(diags("fn f(n: u32) {\n    for i in 0..i {}\n}") == V{"N0001 2:17 unknown name `i`"});
    CHECK(diags("fn f(n: u32) {\n    for i in 0..n\n        invariant i <= n\n    {\n        "
                "assert i < n\n    }\n}")
              .empty());
    CHECK(diags("fn f(n: u32) = forall i in 0..i: i > 0") == V{"N0001 1:31 unknown name `i`"});
    CHECK(diags("fn f() = forall (x: int) @trigger(g(x)): x == x\nfn g(a: int) = a").empty());
}

TEST_CASE("patterns: a bare name refers to a variant or const, any other name binds") {
    CHECK(uses("const K: u32 = 1\nfn f(o: u32) = match o {\n    K => 1\n    x => x\n}") ==
          V{"u32->builtin type", "u32->builtin type", "o->param", "K->const", "x->local"});
    CHECK(uses("enum E { A, B(u8) }\nfn f(e: E) = match e {\n    A => 1\n    B(n) => n\n    E.A "
               "=> 0\n}") == V{"u8->builtin type", "E->enum", "e->param", "A->deferred",
                               "B->deferred", "n->local", "A->variant"});
    CHECK(diags("fn f(o: u32) = match o {\n    x => x\n    _ => x\n}") ==
          V{"N0001 3:10 unknown name `x`"}); // a binding is local to its arm
}

TEST_CASE("special names: result, old, self, fields in invariants, expect in tests") {
    CHECK(diags("fn f() -> u32\n    ensures result > 0 && old(1) == 1\n= 1").empty());
    CHECK(diags("struct P {\n    x: u32\n} invariant x > 0 && self.x > 0\nfn f() = x") ==
          V{"N0001 4:10 unknown name `x`"});
    CHECK(diags("test \"t\" {\n    expect(true)\n}").empty());
    CHECK(diags("fn f() = expect(true)") == V{"N0001 1:10 unknown name `expect`"});
    CHECK(diags("impl P {\n    fn f(self) = self\n}\nstruct P {}").empty());
    CHECK(diags("type Port = u16 where self >= 1024").empty());
}

TEST_CASE("an impl's methods are not module names") {
    CHECK(diags("struct P {}\nimpl P {\n    fn new() = 1\n}\nfn f() = new()") ==
          V{"N0001 5:10 unknown name `new`"});
    CHECK(diags("struct P {}\nimpl Show for P {}") == V{"N0001 2:6 unknown name `Show`"});
}

TEST_CASE("Enum.Variant: an unknown variant is suggested from that enum only") {
    CHECK(uses("enum E { Open }\nfn f() = E.Open") == V{"E->enum", "Open->variant"});
    CHECK(help("enum E { Open }\nfn Opem() = 1\nfn f() = E.Opne") == "did you mean `Open`?");
    CHECK(uses("fn f() = Option.Some(1)") == V{"Option->enum", "Some->variant"});
}

TEST_CASE("did you mean: one edit up to four characters, two above, nothing on a tie") {
    CHECK(help("fn f(length: u32) = lenght") == "did you mean `length`?"); // a swap is one edit
    CHECK(help("fn f(count: u32) = cuont + cont") == "did you mean `count`?");
    CHECK(help("fn f(abcd: u32) = abxy") == "");                           // 2 edits, short name
    CHECK(help("fn f(abcdef: u32) = abcdxy") == "did you mean `abcdef`?"); // 2 edits, long name
    CHECK(help("fn f(ab: u32, ac: u32) = ad") == "");                      // a tie
    CHECK(keel::resolve::edit_distance("kitten", "sitting") == 3);
    CHECK(keel::resolve::edit_distance("ab", "ba") == 1);
    CHECK(keel::resolve::edit_distance("", "abc") == 3);
}

TEST_CASE("one mistake, one message: no N codes inside a broken item, none after a lost one") {
    CHECK(diags("fn f() {\n    let a = )\n    a\n}").empty()); // `a` was never declared
    CHECK(diags("fn f() {\n    let (a) = 1\n    a\n}")
              .empty()); // the let is lost: `a` would be unknown
    CHECK(diags("fn f() {\n    for (i) in 0..3 {\n        i\n    }\n}").empty());
    CHECK(diags("fn (\nfn g() = undefined").empty()); // an item was lost
    CHECK(diags("fn f() = undefined") == V{"N0001 1:10 unknown name `undefined`"});
}

TEST_CASE("declarations: every declaring node maps to its definition") {
    const auto p = run("fn f(a: u32) {\n    let b = a\n    b\n}");
    const auto& fn = keel::ast::as<keel::ast::FnItem>(*p->module->items[0]);
    const auto* let = fn.body->kind == keel::ast::ExprKind::Block
                          ? keel::ast::as<keel::ast::BlockExpr>(*fn.body).stmts[0]
                          : nullptr;
    REQUIRE(let != nullptr);
    const keel::resolve::DefId b = p->r.decl_of(let);
    REQUIRE(b.valid());
    CHECK(p->r.defs[b].kind == DefKind::Local);
    const auto* tail = keel::ast::as<keel::ast::BlockExpr>(*fn.body).tail;
    CHECK(p->r.use_of(tail)->def == b);
    CHECK(p->r.defs[p->r.decl_of(&fn.params[0])].kind == DefKind::Param);
    CHECK(p->r.items.size() == 1);
}

TEST_CASE("use defines its last segment, and a duplicate of an item is N0002") {
    CHECK(uses("use std.io\nfn f() = io.println(1)") == V{"io->import"});
    CHECK(diags("use std.io\nfn io() = 1") == V{"N0002 2:4 `io` is defined twice"});
}

TEST_CASE("prelude_matches_manual: the built-in names are exactly keel-modules(7) PRELUDE's") {
    std::ifstream in(KEEL_SOURCE_DIR "/manual/keel-modules.7.md");
    REQUIRE(in);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string page = ss.str();
    const auto at = page.find("## PRELUDE");
    REQUIRE(at != std::string::npos);
    const std::string section = page.substr(at, page.find("## DIAGNOSTICS") - at);
    std::set<std::string> manual;
    const std::regex code("`([^`]+)`");
    for (auto m = std::sregex_iterator(section.begin(), section.end(), code);
         m != std::sregex_iterator(); ++m) {
        std::istringstream words((*m)[1].str());
        for (std::string w; words >> w;) {
            if (w.find('.') == std::string::npos) { // std.core etc. are modules, not names
                manual.insert(w.substr(0, w.find(',')));
            }
        }
    }
    const auto p = run("");
    std::set<std::string> builtin;
    for (const auto& d : p->r.defs.all()) {
        builtin.insert(std::string(p->names.str(d.name)));
    }
    // documented elsewhere in the page: `expect` (NAMES table), Ordering's variants (bare only by
    // type, keel-types(7))
    for (const char* n : {"expect", "Less", "Equal", "Greater"}) {
        CHECK(builtin.erase(n) == 1);
    }
    CHECK(manual == builtin);
    for (const auto& name : manual) { // and each one really is in scope
        CHECK_MESSAGE(diags("fn f() = " + name).empty(), name);
    }
}

TEST_CASE("every example that parses resolves without an N error") {
    for (const auto& entry : std::filesystem::directory_iterator(KEEL_SOURCE_DIR "/examples")) {
        std::ifstream in(entry.path());
        std::stringstream ss;
        ss << in.rdbuf();
        const auto p = run(ss.str());
        if (p->sink.error_count() > 0) {
            bool parse_error = false;
            for (const auto& d : p->sink.reported()) {
                parse_error = parse_error || keel::code_name(d.code)[0] != 'N';
            }
            CHECK_MESSAGE(parse_error, entry.path().filename().string());
        }
    }
}
