// Unit tests for KIR (KEEL-070): what lowering makes of each construct, and what the validator
// catches in KIR that is wrong by hand.
#include "keel/lex.h"
#include "keel/own.h"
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
    keel::own::Program kir;
};

std::unique_ptr<Lowered> lower(const std::string& src) {
    auto p = std::make_unique<Lowered>();
    const keel::FileId f = p->sm.add("k.kl", src);
    const auto tokens = keel::lex::lex(f, p->sm.text(f), p->names, p->sink);
    const auto& m = keel::parse::parse(f, tokens, p->names, p->arena, p->sink);
    const auto r = keel::resolve::resolve(m, p->names, p->sink);
    auto t = keel::types::check(m, r, p->names, p->sink);
    REQUIRE(p->sink.reported().empty());
    p->hir = keel::types::lower(m, r, p->names, t);
    p->kir = keel::own::lower(p->hir);
    REQUIRE(keel::own::validate(p->kir, p->hir).empty());
    return p;
}

std::string dump(const Lowered& p) {
    return keel::own::dump(p.kir, p.hir, p.names);
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

bool reports(const Lowered& p, const std::string& part) {
    const auto problems = keel::own::validate(p.kir, p.hir);
    return std::any_of(problems.begin(), problems.end(),
                       [&](const std::string& s) { return has(s, part); });
}

} // namespace

TEST_CASE("KIR: one body per exec function, with no ghost or spec code in it") {
    const auto p = lower("spec fn sq(x: int) -> int = x * x\n"
                         "lemma pos(x: int)\n    ensures sq(x) >= 0\n{\n}\n"
                         "fn f(x: u8) -> u8\n    requires x < 10\n{\n"
                         "    pos(x)\n    ghost let g = sq(x)\n    assert g >= 0\n    x + 1\n}\n");
    REQUIRE(p->kir.bodies.size() == 1);
    const std::string d = dump(*p);
    CHECK(has(d, "fn f(_1) -> u8 {"));
    CHECK(!has(d, "// g")); // the ghost let
    CHECK(!has(d, "call")); // the lemma
    CHECK(has(d, "_2 = _1 + 1_u8\n        _0 = _2\n        return"));
}

TEST_CASE("KIR: a named local's storage begins at its let and ends with its block, on every exit") {
    const auto p = lower("fn f(n: u32) -> u32 {\n    var i: u32 = 0\n    while i < n\n"
                         "        decreases n - i\n    {\n        let j = i\n"
                         "        if j == 3 { break }\n        if j == 4 { return j }\n"
                         "        i = j + 1\n    }\n    i\n}\n");
    const std::string d = dump(*p);
    CHECK(has(d, "live _2"));
    CHECK(has(d, "live _4")); // j
    // break and return leave j's scope, and return leaves i's too: three ends of j in all
    std::size_t deaths = 0;
    for (std::size_t at = d.find("dead _4"); at != std::string::npos;
         at = d.find("dead _4", at + 1)) {
        ++deaths;
    }
    CHECK(deaths == 3);
}

TEST_CASE("KIR: places project through references, and `op=` computes its place once") {
    const auto p = lower("struct P {\n    a: u32\n    b: [u32; 4]\n}\n"
                         "fn idx() -> usize\n    ensures result == 1\n= 1\n"
                         "fn f(p: &mut P) {\n    p.b[idx()] += 1\n}\n");
    const std::string d = dump(*p);
    CHECK(has(d, "_2 = call idx()"));
    CHECK(d.find("call idx") == d.rfind("call idx")); // once
    CHECK(has(d, "(*_1).1[_2] = _3"));
}

TEST_CASE(
    "KIR: && and || branch, and a match tests each arm, binds from the variant, then its guard") {
    const auto p = lower("fn f(o: Option<u32>, b: bool) -> u32 {\n    let c = b && true\n"
                         "    match o {\n        Some(x) if c => x,\n        _ => 0,\n    }\n}\n");
    const std::string d = dump(*p);
    CHECK(has(d, "matches(_1, #0(x))"));
    CHECK(has(d, "= (_1 as #0.0)"));
    CHECK(has(d, "matches(_1, _)"));
    CHECK(has(d, "unreachable")); // past the last arm
}

TEST_CASE("KIR: each payload of a variant is its own place") {
    const auto p = lower("enum E {\n    A(u8, u8)\n    B\n}\n"
                         "fn f(e: E) -> u8 = match e {\n    A(x, y) => y,\n    B => 0,\n}\n");
    const std::string d = dump(*p);
    CHECK(has(d, "= (_1 as #0.0)"));
    CHECK(has(d, "= (_1 as #0.1)"));
}

TEST_CASE("KIR: references, slicing and calls that never return") {
    const auto p = lower("fn f(a: &mut [u8; 4]) -> usize {\n    let s = &a[1..3]\n"
                         "    let r = &mut a[0]\n    *r = 2\n    s.len\n}\n"
                         "fn g(x: u8) -> u8 {\n    if x > 3 { panic(\"no\") }\n    x\n}\n");
    const std::string d = dump(*p);
    CHECK(has(d, "= &(*_1)[1_usize..3_usize]"));
    CHECK(has(d, "= &mut (*_1)["));
    CHECK(has(d, "(*_6) = 2_u8")); // through r
    CHECK(has(d, "call panic(\"no\")\n        unreachable"));
}

namespace {

std::unique_ptr<Lowered> simple() {
    return lower("fn f(x: u32) -> u32 {\n    let y = x + 1\n    y\n}\n");
}

std::vector<keel::own::Stmt>& entry_stmts(Lowered& p) {
    return p.kir.bodies[0].blocks[0].stmts;
}

void erase_first(std::vector<keel::own::Stmt>& stmts, keel::own::StmtKind kind) {
    const auto at = std::find_if(stmts.begin(), stmts.end(),
                                 [&](const keel::own::Stmt& s) { return s.kind == kind; });
    REQUIRE(at != stmts.end());
    stmts.erase(at);
}

} // namespace

TEST_CASE("KIR validator: what it catches in KIR that is wrong: blocks and jumps") {
    auto p = simple();
    p->kir.bodies[0].blocks[0].term.kind = keel::own::TermKind::None;
    CHECK(reports(*p, "not terminated"));
    p->kir.bodies[0].blocks[0].term = {keel::own::TermKind::Goto, {}, 9, 0, {}};
    CHECK(reports(*p, "bb9, which does not exist"));
}

TEST_CASE("KIR validator: what it catches in KIR that is wrong: places and rvalues") {
    auto p = simple();
    entry_stmts(*p)[0].dest.local = 99;
    CHECK(reports(*p, "_99 is not a local"));
    p = simple();
    entry_stmts(*p)[0].dest.projs.push_back({keel::own::ProjKind::Deref, 0, 0, 0, {}});
    CHECK(reports(*p, "a deref of a u32"));
    p = simple();
    entry_stmts(*p)[0].rvalue.ops.clear();
    CHECK(reports(*p, "operands, not 2"));
}

TEST_CASE("KIR validator: what it catches in KIR that is wrong: storage") {
    auto p = simple(); // y's end removed: live at the return
    erase_first(entry_stmts(*p), keel::own::StmtKind::StorageDead);
    CHECK(reports(*p, "still live"));
    p = simple(); // a second start
    auto& stmts = entry_stmts(*p);
    const auto live = std::find_if(stmts.begin(), stmts.end(), [](const keel::own::Stmt& s) {
        return s.kind == keel::own::StmtKind::StorageLive;
    });
    REQUIRE(live != stmts.end());
    stmts.insert(live, *live);
    CHECK(reports(*p, "made live twice"));
    p = simple(); // storage of a parameter
    for (keel::own::Stmt& s : entry_stmts(*p)) {
        if (s.kind == keel::own::StmtKind::StorageLive) {
            s.local = 1;
        }
    }
    CHECK(reports(*p, "not a named local of the body"));
}

TEST_CASE("KIR validator: what it catches in KIR that is wrong: joins") {
    // y ends in one branch only: the join is reached with different locals live
    auto p = lower("fn g(c: bool) {\n    if c {\n        let y = 1\n    }\n}\n");
    for (keel::own::Block& b : p->kir.bodies[0].blocks) {
        if (std::any_of(b.stmts.begin(), b.stmts.end(), [](const keel::own::Stmt& s) {
                return s.kind == keel::own::StmtKind::StorageDead;
            })) {
            erase_first(b.stmts, keel::own::StmtKind::StorageDead);
            break;
        }
    }
    CHECK(reports(*p, "is reached with different locals live"));
}

// ---- The aliasing validator (KEEL-075)

#include <fstream>
#include <regex>
#include <set>
#include <sstream>

namespace {

std::string read_file(const std::string& path) {
    const std::ifstream in(path);
    REQUIRE(in.good());
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// What the validator reports on a program, bypassing the borrow checker: the line of each access,
// and the lines of the function it is in.
struct Found {
    std::uint32_t line;
    std::uint32_t first, last;
};
std::vector<Found> validator_finds(const Lowered& p) {
    std::vector<Found> out;
    for (const keel::own::AliasProblem& a : keel::own::check_aliasing(p.kir, p.hir)) {
        REQUIRE(a.function != nullptr);
        const keel::Span f = a.function->span;
        out.push_back({p.sm.line_col(a.at.file, a.at.lo).line, p.sm.line_col(f.file, f.lo).line,
                       p.sm.line_col(f.file, f.hi).line});
    }
    return out;
}

std::set<std::uint32_t> expected_lines(const std::string& src) {
    std::set<std::uint32_t> out;
    const std::regex at(R"(EXPECT-CODE: O000[234] @ (\d+):\d+)");
    for (auto it = std::sregex_iterator(src.begin(), src.end(), at); it != std::sregex_iterator();
         ++it) {
        out.insert(static_cast<std::uint32_t>(std::stoul((*it)[1].str())));
    }
    return out;
}

} // namespace

TEST_CASE("aliasing validator: finds the borrow checker's traps on its own") {
    // Every O0002 to O0004 trap, and nothing outside the trap functions (the checker reports a
    // loan's first conflict only; the validator may find a second one in the same function).
    for (const std::string name : {"borrows-O0002.kl", "borrows-O0003.kl", "borrows-O0004.kl"}) {
        const std::string src =
            read_file(std::string(KEEL_SOURCE_DIR) + "/tests/regress/own/" + name);
        const auto p = lower(src);
        const std::vector<Found> found = validator_finds(*p);
        const std::set<std::uint32_t> want = expected_lines(src);
        for (const std::uint32_t l : want) {
            CHECK_MESSAGE(std::any_of(found.begin(), found.end(),
                                      [&](const Found& f) { return f.line == l; }),
                          name, ": the trap at line ", l, " is not found");
        }
        for (const Found& f : found) {
            CHECK_MESSAGE(std::any_of(want.begin(), want.end(),
                                      [&](std::uint32_t l) { return f.first <= l && l <= f.last; }),
                          name, ": line ", f.line, " is reported in a function with no trap");
        }
    }
}

TEST_CASE("aliasing validator: accepts what the borrow checker accepts") {
    const auto p =
        lower(read_file(std::string(KEEL_SOURCE_DIR) + "/tests/regress/own/borrows-ok.kl"));
    CHECK(validator_finds(*p).empty());
}

TEST_CASE("aliasing validator: what a local holds is per point, not per body") {
    // r first borrows n, then m: after the rebinding, writing n is fine (the checker agrees,
    // since r's loan of n is not live, whatever r carries).
    const auto p =
        lower("fn f() {\n    var n: u32 = 1\n    var m: u32 = 2\n"
              "    var r = &mut n\n    *r = 3\n    r = &mut m\n    n = 4\n    *r = 5\n}\n");
    CHECK(validator_finds(*p).empty());
}

// ---- The drop checker (KEEL-073): it must say so when a program does not drop each value
// exactly once. Without std.core there is no `impl Drop`, so `N` is marked as one that has.

namespace {

std::unique_ptr<Lowered> with_drop(const std::string& src, int elaborations) {
    auto p =
        lower("struct N {\n    id: u8\n}\nfn mk() -> N = N { id: 1 }\nfn take(n: N) {}\n" + src);
    for (auto& [def, adt] : p->hir.adts) {
        if (p->names.str(adt.name) == "N") {
            adt.drop = def; // anything valid: it needs dropping
        }
    }
    for (int i = 0; i < elaborations; ++i) {
        keel::own::elaborate_drops(p->hir);
    }
    REQUIRE(keel::hir::validate(p->hir).empty());
    p->kir = keel::own::lower(p->hir);
    REQUIRE(keel::own::validate(p->kir, p->hir).empty());
    return p;
}

std::string drop_problems(const Lowered& p) {
    std::string out;
    for (const std::string& s : keel::own::check_drops(p.kir, p.hir, p.names)) {
        out += s + "\n";
    }
    return out;
}

} // namespace

TEST_CASE("drop checker: a value never dropped, at its scope's end and at a return") {
    const auto p = with_drop("fn f() {\n    let x = mk()\n}\nfn g(n: N) {}\n", 0);
    const std::string found = drop_problems(*p);
    CHECK(has(found, "fn f, bb0: `_2` ends still owning a value, never dropped"));
    CHECK(has(found, "fn g, bb0: returns with `_1` still owning a value, never dropped"));
}

TEST_CASE("drop checker: a value written over before it is dropped") {
    const auto p = with_drop("fn f() {\n    var x = mk()\n    x = mk()\n    take(x)\n}\n", 0);
    CHECK(has(drop_problems(*p), "writes `_2` over a value never dropped"));
}

TEST_CASE("drop checker: a value dropped twice, or after it moved") {
    const auto p =
        with_drop("fn f(c: bool) {\n    let x = mk()\n    if c {\n        take(x)\n    }\n}\n", 2);
    CHECK(has(drop_problems(*p), "drops `_"));
}

TEST_CASE("drop checker: elaborated once, each value dropped or moved exactly once") {
    const auto p =
        with_drop("fn f(c: bool) {\n    let x = mk()\n    if c {\n        take(x)\n    }\n}\n"
                  "fn g(c: bool) -> N {\n    var y = mk()\n    y = mk()\n    if c {\n        "
                  "return y\n    }\n    mk()\n}\n",
                  1);
    CHECK(drop_problems(*p).empty());
    CHECK(!p->hir.functions.empty());
    const auto f = std::find_if(p->hir.functions.begin(), p->hir.functions.end(),
                                [&](const keel::hir::Function& fn) {
                                    return fn.name.valid() && p->names.str(fn.name) == "f";
                                });
    REQUIRE(f != p->hir.functions.end());
    CHECK(f->drop_flags.size() == 1); // x moves on one path only: one flag
}
