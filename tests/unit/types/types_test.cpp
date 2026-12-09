// Unit tests for keel_types (KEEL-021): the rules of keel-types(7) TYPE CHECKING.
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using V = std::vector<std::string>;
using keel::types::IntKind;
using keel::types::TypeKind;

struct Checked {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    keel::FileId file;
    const keel::ast::Module* module = nullptr;
    keel::resolve::Resolution r;
    keel::types::Typing t;
};

std::unique_ptr<Checked> run(std::string_view src) {
    auto p = std::make_unique<Checked>();
    p->file = p->sm.add("t.kl", std::string(src));
    const auto tokens = keel::lex::lex(p->file, p->sm.text(p->file), p->names, p->sink);
    p->module = &keel::parse::parse(p->file, tokens, p->names, p->arena, p->sink);
    p->r = keel::resolve::resolve(*p->module, p->names, p->sink);
    p->t = keel::types::check(*p->module, p->r, p->names, p->sink);
    return p;
}

// "CODE line:col message" for every diagnostic.
V errors(std::string_view src) {
    const auto p = run(src);
    V out;
    for (const auto& d : p->sink.sorted()) {
        const auto at = p->sm.line_col(p->file, d.primary->lo);
        out.push_back(std::string(keel::code_name(d.code)) + " " + std::to_string(at.line) + ":" +
                      std::to_string(at.col) + " " + d.message);
    }
    return out;
}

// The type of the outermost expression whose source text is exactly `text` (first match).
std::string type_of(std::string_view src, std::string_view text) {
    const auto p = run(src);
    const std::string_view all = p->sm.text(p->file);
    const keel::ast::Expr* best = nullptr;
    for (const auto& [e, t] : p->t.exprs) {
        if (all.substr(e->span.lo, e->span.len()) == text &&
            (best == nullptr || e->span.lo < best->span.lo ||
             (e->span.lo == best->span.lo && e->span.len() > best->span.len()))) {
            best = e;
        }
    }
    return best == nullptr ? "<untyped>" : p->t.types.name(p->t.exprs.at(best));
}

} // namespace

TEST_CASE("TypeTable: hash-consing makes TypeId equality type equality") {
    keel::types::TypeTable t;
    const auto u8 = t.integer(IntKind::U8);
    CHECK(u8 == t.integer(IntKind::U8));
    CHECK(u8 != t.integer(IntKind::I8));
    CHECK(t.fn({u8, t.boolean()}, t.unit()) == t.fn({u8, t.boolean()}, t.unit()));
    CHECK(t.fn({u8}, t.unit()) != t.fn({u8}, t.never()));
    CHECK(t.name(t.fn({u8, t.boolean()}, t.unit())) == "fn(u8, bool) -> ()");
    CHECK(t.math(true) != t.math(false));
    CHECK(t.name(t.math(true)) == "nat");
}

TEST_CASE("fits: the range of every integer type, with one more below zero for signed types") {
    using keel::types::fits;
    CHECK(fits(IntKind::U8, 255, false));
    CHECK(!fits(IntKind::U8, 256, false));
    CHECK(!fits(IntKind::U8, 1, true));
    CHECK(fits(IntKind::U8, 0, true));
    CHECK(fits(IntKind::I8, 127, false));
    CHECK(!fits(IntKind::I8, 128, false));
    CHECK(fits(IntKind::I8, 128, true));
    CHECK(!fits(IntKind::I8, 129, true));
    CHECK(fits(IntKind::U64, UINT64_MAX, false));
    CHECK(fits(IntKind::I64, std::uint64_t{1} << 63, true));
}

TEST_CASE("literals take the expected type, else i32, and must fit it") {
    CHECK(type_of("fn f() {\n    let x = 7\n}", "7") == "i32");
    CHECK(type_of("fn f() -> u8 = 7", "7") == "u8");
    CHECK(type_of("fn f(x: u64) -> u64 = x + 1", "1") == "u64");
    CHECK(type_of("fn f(x: u64) -> u64 = 1 + x", "1") == "u64"); // the literal on the left, too
    CHECK(type_of("fn f(x: u8) -> bool = x == 200", "200") == "u8");
    CHECK(type_of("fn f(x: u16) -> bool = 1 < x <= 9", "9") == "u16");
    CHECK(type_of("fn f() -> u8 = 0xFFu8", "0xFFu8") == "u8");
    CHECK(type_of("fn f() -> u8 = b'a'", "b'a'") == "u8");
    CHECK(type_of("fn f() -> i8 = -128", "-128") == "i8");
    CHECK(errors("fn f() -> i8 = 128") == V{"T0001 1:16 the literal `128` does not fit `i8`"});
    CHECK(errors("const A: u8 = 256u8") ==
          V{"L0004 1:15 `256u8` does not fit `u8`"}); // the lexer said so: one message
    CHECK(errors("const A: i8 = 128i8") == V{"T0001 1:15 the literal `128i8` does not fit `i8`"});
    CHECK(errors("const A: i8 = -128i8").empty());
    CHECK(errors("fn f() -> u8 = -1") == V{"T0001 1:16 the literal `-1` does not fit `u8`"});
    CHECK(errors("fn f() -> bool = 1") ==
          V{"T0001 1:18 expected `bool`, found an integer literal"});
}

TEST_CASE("operators: integers of one type, bool for logic, bool from comparisons") {
    CHECK(type_of("fn f(a: u8, b: u8) -> u8 = a * b + a", "a * b + a") == "u8");
    CHECK(type_of("fn f(a: u8, b: u32) -> u8 = a << b", "a << b") == "u8"); // any shift amount
    CHECK(type_of("fn f(a: i32) -> i32 = !a", "!a") == "i32");              // bitwise not
    CHECK(type_of("fn f(a: bool) -> bool = !a && true", "!a && true") == "bool");
    CHECK(errors("fn f(a: u8, b: u32) -> u8 = a + b") ==
          V{"T0001 1:33 expected `u8`, found `u32`"});
    CHECK(errors("fn f(a: bool) -> u8 = a + 1") == V{"T0001 1:23 expected `u8`, found `bool`"});
    CHECK(errors("fn f(a: u8) -> bool = a && true") == V{"T0001 1:23 expected `bool`, found `u8`"});
    CHECK(errors("fn f(a: bool, b: bool) -> bool = a < b") ==
          V{"T0001 1:34 expected an integer, found `bool`"});
    CHECK(errors("fn f(a: bool, b: bool) -> bool = a == b").empty()); // == takes any type
}

TEST_CASE("as converts between integer types only") {
    CHECK(type_of("fn f(x: u8) -> u64 = x as u64", "x as u64") == "u64");
    CHECK(errors("fn f(x: bool) -> u8 = x as u8") ==
          V{"T0001 1:23 `as` converts between integer types; `bool` is not one"});
    CHECK(errors("fn f(x: u8) -> bool = x as bool") ==
          V{"T0001 1:28 `as` converts between integer types; `bool` is not one"});
}

TEST_CASE("if, blocks and never") {
    CHECK(type_of("fn f(c: bool) {\n    let x = if c { 1u8 } else { 2 }\n}",
                  "if c { 1u8 } else { 2 }") == "u8");
    CHECK(errors("fn f(c: bool) -> u8 = if c { 1 }") ==
          V{"T0001 1:28 expected `u8`, found `()`"}); // no else: ()
    CHECK(errors("fn f(c: u8) -> u8 = if c { 1 } else { 2 }") ==
          V{"T0001 1:24 expected `bool`, found `u8`"});
    CHECK(errors("fn f(c: bool) {\n    if c { 1 }\n    let x = 0\n}") ==
          V{"T0001 2:12 expected `()`, found an integer literal"}); // without else, the block is ()
    CHECK(errors("fn f(c: bool) -> bool = if c { 0 } else { 1 }") ==
          V{"T0001 1:32 expected `bool`, found an integer literal"}); // once, not per branch
    CHECK(errors("fn f() -> u32 {\n    return 1\n}").empty());        // ends with return: never
    CHECK(errors("fn f(c: bool) -> u32 = if c { 1 } else { panic(\"no\") }").empty());
    CHECK(errors("fn f() -> u32 {\n    let x = 1\n}") == V{"T0001 3:1 expected `u32`, found `()`"});
    CHECK(errors("fn f() -> u32 {\n    return true\n}") ==
          V{"T0001 2:12 expected `u32`, found `bool`"});
}

TEST_CASE("calls: arity and argument types, and only functions can be called") {
    CHECK(type_of("fn g(a: u8) -> bool = a == 0\nfn f() -> bool = g(3)", "g(3)") == "bool");
    CHECK(type_of("fn g(a: u8) -> bool = a == 0\nfn f() -> bool = g(3)", "3") == "u8");
    CHECK(errors("fn g(a: u8) -> u8 = a\nfn f() -> u8 = g(true)") ==
          V{"T0001 2:18 expected `u8`, found `bool`"});
    CHECK(errors("fn f() = panic(1)") == V{"T0001 1:16 expected `str`, found an integer literal"});
    CHECK(errors("fn f() = expect(true)") ==
          V{"N0001 1:10 unknown name `expect`"}); // and no type error after it
}

TEST_CASE("let and var: inference, annotations, and only var is assignable") {
    CHECK(type_of("fn f() -> u16 {\n    let x = 5u16\n    x\n}", "x") == "u16");
    CHECK(errors("fn f() {\n    var x: u8 = 1\n    x += 2\n    x = 3\n}").empty());
    CHECK(errors("fn f() {\n    var x: u8 = 1\n    x = true\n}") ==
          V{"T0001 3:9 expected `u8`, found `bool`"});
    CHECK(errors("fn f() {\n    var b = true\n    b += 1\n}") ==
          V{"T0001 3:5 expected an integer, found `bool`"});
    CHECK(errors("fn f() {\n    let x = 1\n    x = 2\n}") ==
          V{"T0006 3:5 cannot assign to `x`: it is a `let`"});
}

TEST_CASE("T.MIN and T.MAX, and a type is not a value") {
    CHECK(type_of("fn f() -> u16 = u16.MAX", "u16.MAX") == "u16");
    CHECK(errors("fn f() -> u16 = u16") == V{"T0001 1:17 expected a value, found the type `u16`"});
    CHECK(errors("fn f() -> bool = bool.MAX") == V{"T0004 1:23 `bool` has no `MAX`"});
}

TEST_CASE("in contracts integers are mathematical: types mix, arithmetic gives int") {
    CHECK(
        errors("fn f(a: u8, b: u64) -> u64\n    ensures result == a * b\n= a as u64 * b").empty());
    CHECK(type_of("fn f(a: u8, b: u64)\n    requires a + b > 0\n{}", "a + b") == "int");
    CHECK(errors("fn f(a: u8, b: u64)\n    requires a + b\n{}") ==
          V{"T0001 2:14 expected `bool`, found `int`"});
    CHECK(errors("fn f(a: u8, b: u64) -> u8 = a + b") ==
          V{"T0001 1:33 expected `u8`, found `u64`"});
}

TEST_CASE("names from imports, and constructs a later ticket types, are opaque: no false errors") {
    // std.io is built in (W1, std.io(3)); every other std module and item is opaque until KEEL-090.
    CHECK(errors("use std.net.{get}\nfn f() = get(1, true)").empty());
    CHECK(errors("use std.fs\nfn f() = fs.read(1, true)").empty());
    CHECK(errors("fn f(a: [u8; 4]) -> u8 = a[0] + 1").empty());
}

TEST_CASE("every example type-checks with no T error") {
    // An attribute keel-layout(7) lists but a later ticket implements (`@repr`, KEEL-083) is
    // T0001 "not available yet" (KEEL-081): a construct to come, not a false error.
    for (const auto& entry : std::filesystem::directory_iterator(KEEL_SOURCE_DIR "/examples")) {
        std::ifstream in(entry.path());
        std::stringstream ss;
        ss << in.rdbuf();
        for (const auto& e : errors(ss.str())) {
            const std::string where = entry.path().filename().string() + ": " + e;
            CHECK_MESSAGE((e[0] != 'T' || e.ends_with("is not available yet")), where);
        }
    }
}

TEST_CASE("modes: contracts, assert, ghost let and lemma statements may use spec values") {
    const std::string pre =
        "spec fn ok(a: u32) -> bool = a > 0\nlemma l(n: u32)\n    ensures n >= 0\n{}\n";
    CHECK(
        errors(pre +
               "fn f(x: u32)\n    requires ok(x) && forall i in 0..x: i < x\n{\n    ghost let g = "
               "x\n    l(x)\n    assert g == x ==> ok(g)\n}")
            .empty());
    CHECK(errors(pre + "fn f(x: u32) -> bool = ok(x)") ==
          V{"T0010 5:24 `ok` is a spec fn: compiled code cannot use it"});
    CHECK(errors(pre + "fn f(x: u32) {\n    let y = l(x)\n}") ==
          V{"T0010 6:13 `l` is a lemma: call it as a statement of its own, not for a value"});
    CHECK(errors("fn f(x: u32) -> bool = forall i in 0..x: i < x") ==
          V{"T0010 1:24 `forall` is spec-only"});
    CHECK(errors("fn f(x: bool) -> bool = x <==> x") == V{"T0010 1:25 `<==>` is spec-only"});
}

TEST_CASE("modes: a spec fn's body is spec, a lemma's ghost, and both may hold spec types") {
    CHECK(errors("spec fn s(a: int) -> nat = 0").empty());
    CHECK(errors("spec fn s(a: u32) -> bool = forall i in 0..a: i < a").empty());
    CHECK(errors("lemma l(a: int)\n    ensures a == a\n{\n    let x = a\n}").empty());
    CHECK(errors("fn f(a: int) {}") ==
          V{"T0012 1:9 `int` is a spec-only type: compiled code cannot hold it"});
    CHECK(errors("fn f() {\n    ghost let x: int = 1\n}").empty()); // ghost may hold one
}

TEST_CASE("modes: every expression's mode is recorded, and the validator agrees") {
    const auto p = run("fn f(x: u32) -> u32\n    requires x > 0\n{\n    ghost let g = x\n    x\n}");
    std::size_t spec = 0;
    std::size_t ghost = 0;
    std::size_t exec = 0;
    for (const auto& [e, m] : p->t.modes) {
        (m == keel::types::Mode::Spec ? spec : (m == keel::types::Mode::Ghost ? ghost : exec)) += 1;
    }
    CHECK(spec == 3);  // x > 0, x, 0
    CHECK(ghost == 1); // the ghost let's x
    CHECK(exec == 2);  // the body block and its tail x
    CHECK(keel::types::mode_violations(*p->module, p->t).empty());
}

TEST_CASE("literals: every suffix is its type, usize and isize too (BUG-0025)") {
    CHECK(type_of("fn f() -> usize = 0usize", "0usize") == "usize");
    CHECK(type_of("fn f() -> isize = 7isize", "7isize") == "isize");
    CHECK(type_of("fn f() -> usize = 0x1F_usize", "0x1F_usize") == "usize");
    CHECK(type_of("fn f() {\n    let r = 0usize..3\n}", "0usize..3") == "Range<usize>");
}

TEST_CASE("arrays: a length from a literal or a const, elements of one type, literals take it") {
    CHECK(type_of("fn f() {\n    let a = [1u8, 2, 3]\n}", "[1u8, 2, 3]") == "[u8; 3]");
    CHECK(type_of("fn f() {\n    let a = [1, 2u16]\n}", "[1, 2u16]") == "[u16; 2]");
    CHECK(type_of("fn f() {\n    let a = [1, 2]\n}", "[1, 2]") == "[i32; 2]");
    CHECK(type_of("fn f() {\n    let a: [u64; 2] = [1, 2]\n}", "[1, 2]") == "[u64; 2]");
    CHECK(type_of("fn f() {\n    let a = [0u8; 16]\n}", "[0u8; 16]") == "[u8; 16]");
    CHECK(type_of("const N: usize = 4\nfn f(a: [u32; N]) -> u32 = a[0]", "a[0]") == "u32");
    CHECK(errors("fn f() {\n    let a: [u8; 0] = []\n}").empty());
    CHECK(errors("fn f() {\n    let a = []\n}") ==
          V{"T0001 2:13 the element type of `[]` is unknown here"});
    CHECK(errors("fn f() {\n    let a: [u8; 3] = [1, 2]\n}") ==
          V{"T0001 2:22 expected `[u8; 3]`, found `[u8; 2]`"});
    CHECK(errors("fn f() {\n    let a = [1u8, true]\n}") ==
          V{"T0001 2:19 expected `u8`, found `bool`"});
    CHECK(errors("fn f() {\n    let a = [true, 1, 2]\n}") ==
          V{"T0001 2:20 expected `bool`, found an integer literal"}); // one mistake, one message
    CHECK(errors("fn f(n: usize) {\n    let a = [0u8; n]\n}") ==
          V{"T0001 2:19 an array's length must be an integer literal, a `const` or a const "
            "parameter"});
}

TEST_CASE("indexing: a usize gives an element, a range a slice, through references") {
    CHECK(type_of("fn f(a: &[u32], i: usize) -> u32 = a[i]", "a[i]") == "u32");
    CHECK(type_of("fn f(a: &[u32; 4]) -> &[u32] = &a[1..3]", "a[1..3]") == "[u32]");
    CHECK(type_of("fn f(a: & &[u32]) -> usize = a.len", "a.len") == "usize");
    CHECK(type_of("fn f(s: str) -> u8 = s[0]", "s[0]") == "u8"); // a str is its bytes
    CHECK(errors("fn f(a: &[u32], i: u32) -> u32 = a[i]") ==
          V{"T0001 1:36 expected `usize`, found `u32`"});
    CHECK(errors("fn f(x: u32) -> u32 = x[0]") ==
          V{"T0001 1:23 `u32` cannot be indexed: it is not an array or a slice"});
}

TEST_CASE("references: & and &mut, *, and the two coercions") {
    CHECK(type_of("fn f(x: u8) {\n    let r = &x\n}", "&x") == "&u8");
    CHECK(type_of("fn f() {\n    var x = 1u8\n    let r = &mut x\n}", "&mut x") == "&mut u8");
    CHECK(type_of("fn f(r: &u64) -> u64 = *r", "*r") == "u64");
    CHECK(errors("fn g(a: &[u8]) {}\nfn f(a: [u8; 3]) {\n    g(&a)\n}").empty()); // &[T; n] as &[T]
    CHECK(errors("fn g(a: &u8) {}\nfn f(a: &mut u8) {\n    g(a)\n}").empty());    // &mut T as &T
    CHECK(errors("fn g(a: &mut u8) {}\nfn f(a: &u8) {\n    g(a)\n}") ==
          V{"T0001 3:7 expected `&mut u8`, found `&u8`"});
    CHECK(errors("fn f(x: u8) -> u8 = *x") == V{"T0001 1:22 `*` needs a reference, found `u8`"});
}

TEST_CASE("for: over a range, the variable has its element type, and anything else is T0001") {
    CHECK(type_of("fn f(n: u16) {\n    for i in 0..n {\n        let x = i\n    }\n}", "x = i") ==
          "<untyped>"); // (a statement, not an expression)
    CHECK(errors("fn f(n: u16) {\n    for i in 0..n {\n        let x: u16 = i\n    }\n}").empty());
    CHECK(errors("fn f(n: u16) {\n    for i in 1..=n {\n        let x: u16 = i\n    }\n}").empty());
    CHECK(errors("fn f(a: &[u8]) {\n    for x in a {}\n}") ==
          V{"T0001 2:14 a `for` loop runs over a range like `0..n`, not `&[u8]`"});
    CHECK(errors("spec fn s(a: &[u8]) -> bool = forall i in 0..a.len: a[i] > 0").empty());
}

TEST_CASE("std.io in W1: built-in functions with signatures, after `use std.io` (std.io(3))") {
    const std::string use = "use std.io\n";
    CHECK(errors(use +
                 "fn f() {\n    io.println(\"hi\")\n    io.println_u64(7)\n    io.print_i64(-1)\n}")
              .empty());
    CHECK(errors(use + "fn f() {\n    io.println(5)\n}") ==
          V{"T0001 3:16 expected `str`, found an integer literal"});
    CHECK(errors(use + "fn f(x: u32) {\n    io.println_u64(x)\n}") ==
          V{"T0001 3:20 expected `u64`, found `u32`"});
    CHECK(errors(use + "fn f() {\n    io.printline(\"x\")\n}") ==
          V{"T0004 3:8 `std.io` has no `printline`"}); // two edits from println: no guess
    CHECK(errors(use + "fn f() {\n    io.printn(\"x\")\n}") ==
          V{"T0004 3:8 `std.io` has no `printn`"}); // print and println tie: no guess
    CHECK(errors(use + "fn f() {\n    io.prinln(\"x\")\n}") ==
          V{"T0004 3:8 `std.io` has no `prinln`"});
    CHECK(type_of(use + "fn f() {\n    io.print(\"x\")\n}", "io.print(\"x\")") == "()");
}
