// Unit tests for the canonical printer (KEEL-014), one block per rule of keel-fmt(1) LAYOUT, then
// the parenthesization rules. `fmt(src)` parses src and prints it.
#include "keel/fmt.h"
#include "keel/parse.h"

#include <doctest/doctest.h>

#include <string>

namespace {

std::string fmt(const std::string& src) {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("f.kl", src);
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
    const keel::ast::Module& m = keel::parse::parse(f, tokens, names, arena, sink);
    REQUIRE(sink.reported().empty());
    return keel::fmt::print(m, names, sm.text(f));
}

// The expression part of `fn f() = <e>` after printing.
std::string expr(const std::string& e) {
    const std::string out = fmt("fn f() = " + e);
    REQUIRE(out.starts_with("fn f() = "));
    return out.substr(9, out.size() - 10);
}

} // namespace

TEST_CASE("rules 1-3: indentation, blank lines between items, use lines together, doc comments") {
    CHECK(fmt("use a\nuse b\nfn f() = 1\nfn g() = 2") ==
          "use a\nuse b\n\nfn f() = 1\n\nfn g() = 2\n");
    CHECK(fmt("fn f() = 1\nuse a") == "fn f() = 1\n\nuse a\n");
    CHECK(fmt("  /// Doc one.\n   /// Doc two.  \nfn f() = 1") ==
          "/// Doc one.\n/// Doc two.\nfn f() = 1\n");
    CHECK(fmt("fn f() {\n\t\tg()\n}") == "fn f() {\n    g()\n}\n");
}

TEST_CASE("rule 4: signature, contracts, where the body starts") {
    CHECK(fmt("pub fn f( a :u32 ,b:bool )->u64=a") == "pub fn f(a: u32, b: bool) -> u64 = a\n");
    CHECK(fmt("fn f(x: u32) -> u32 requires x > 0 ensures result < x = x - 1") ==
          "fn f(x: u32) -> u32\n    requires x > 0\n    ensures result < x\n= x - 1\n");
    CHECK(fmt("fn f(x: u32)\n    requires x > 0 {\n x\n}") ==
          "fn f(x: u32)\n    requires x > 0\n{\n    x\n}\n");
    CHECK(fmt("fn f() -> u32 { 1 }") == "fn f() -> u32 {\n    1\n}\n");
    CHECK(fmt("fn f() {}") == "fn f() {}\n");
    CHECK(fmt("fn f()\n    requires x\n{}") == "fn f()\n    requires x\n{}\n");
}

TEST_CASE("rules 6-7: blocks, else on the brace line, one-line branches") {
    CHECK(fmt("fn f() { let a = 1; let b = 2; a + b }") ==
          "fn f() {\n    let a = 1\n    let b = 2\n    a + b\n}\n");
    CHECK(fmt("fn f() = if c\n{ a }\nelse\n{ b }") == "fn f() = if c { a } else { b }\n");
    CHECK(fmt("fn f() = if c { a } else if d { b } else { e }") ==
          "fn f() = if c { a } else if d { b } else { e }\n");
    CHECK(fmt("fn f() = if c { g(); a } else { b }") ==
          "fn f() = if c {\n    g()\n    a\n} else { b }\n");
    CHECK(fmt("fn f() { if c { g() } }") == "fn f() {\n    if c { g() }\n}\n");
    CHECK(fmt("fn f() { let v = { let t = 1\n t } }") ==
          "fn f() {\n    let v = {\n        let t = 1\n        t\n    }\n}\n");
}

TEST_CASE("rules 8-9: spacing and prefix operators") {
    CHECK(expr("a+b*-c") == "a + b * -c");
    CHECK(expr("f( a,b )[ i ]") == "f(a, b)[i]");
    CHECK(expr("- - x") == "- -x");
    CHECK(expr("&(&x)") == "&(&x)");
    CHECK(fmt("fn f() {\n x=1\n x+=1\n}") == "fn f() {\n    x = 1\n    x += 1\n}\n");
    CHECK(expr("&mut a[i]") == "&mut a[i]");
}

TEST_CASE("rule 10: parentheses you wrote are kept, and needed ones are added") {
    CHECK(expr("(a + b)") == "(a + b)");
    CHECK(expr("((a))") == "((a))");
    CHECK(expr("(a + b) * c") == "(a + b) * c");
    // An `if` or block as an operand or condition is wrapped (a readability rule; it parses either
    // way).
    CHECK(expr("if if c { 1 } else { 2 } { x } else { y }") ==
          "if (if c { 1 } else { 2 }) { x } else { y }");
    CHECK(expr("{ a } + 1") == "({ a }) + 1");
}

TEST_CASE("rule 11: a semicolon only where it changes meaning") {
    CHECK(fmt("fn f() { g(); h(); }") == "fn f() {\n    g()\n    h();\n}\n");
    CHECK(fmt("fn f() { g(); h() }") == "fn f() {\n    g()\n    h()\n}\n");
    CHECK(fmt("fn f() { let a = 1; }") == "fn f() {\n    let a = 1\n}\n");
}

TEST_CASE("rule 5 and W2 forms (KEEL-016)") {
    CHECK(fmt("fn f() { while i < n invariant i <= n decreases n - i { i += 1 } }") ==
          "fn f() {\n    while i < n\n        invariant i <= n\n        decreases n - i\n    {\n   "
          "     i += 1\n    }\n}\n");
    CHECK(fmt("fn f() { for i in 0 .. n { s += i } }") ==
          "fn f() {\n    for i in 0..n { s += i }\n}\n");
    CHECK(fmt("fn f() { for i in 0..n { s += i\n t += i } }") ==
          "fn f() {\n    for i in 0..n {\n        s += i\n        t += i\n    }\n}\n");
    CHECK(fmt("fn f() { if c { g() } }") == "fn f() {\n    if c { g() }\n}\n");
    CHECK(fmt("fn f() { if c { g(); } }") == "fn f() {\n    if c { g(); }\n}\n");
    CHECK(expr("a + 1 ..= b") == "a + 1..=b");
    CHECK(fmt("const  N:u32=64") == "const N: u32 = 64\n");
    CHECK(expr("[ 1,2 ]") == "[1, 2]");
    CHECK(expr("[0 ;64]") == "[0; 64]");
    CHECK(expr("(forall i in r: p) && q") == "(forall i in r: p) && q");
    CHECK(expr("forall (x:int,y:u32)@trigger(f(x)):x>y") ==
          "forall (x: int, y: u32) @trigger(f(x)): x > y");
    CHECK(fmt("fn f(a:&mut [u8;4],b:&[u32]) = a") == "fn f(a: &mut [u8; 4], b: &[u32]) = a\n");
}

TEST_CASE("the printed text of every example in examples/ that parses is stable") {
    for (const std::string src :
         {"use std.io\n\nfn main() {\n    io.println(\"Hello, proof\")\n}\n",
          "fn clamp(x: i32, lo: i32, hi: i32) -> i32\n    requires lo <= hi\n    ensures lo <= "
          "result <= hi\n"
          "= if x < lo { lo } else if x > hi { hi } else { x }\n"}) {
        CHECK(fmt(src) == src);
    }
}

TEST_CASE("rules 12-14: structs, enums, struct literals, match arms, impl items (KEEL-017)") {
    CHECK(fmt("struct P {  x:u32,y:u8 } invariant x<y") ==
          "struct P {\n    x: u32\n    y: u8\n} invariant x < y\n");
    CHECK(fmt("struct E {}") == "struct E {}\n");
    CHECK(fmt("enum S {\n    A\n    B(u8)\n}") == "enum S { A, B(u8) }\n");
    CHECK(fmt("impl P {\n    fn a(self) = 1\n    fn b(&mut self) = 2\n}") ==
          "impl P {\n    fn a(self) = 1\n\n    fn b(&mut self) = 2\n}\n");
    CHECK(expr("P{x:1,y:2}") == "P { x: 1, y: 2 }");
    CHECK(expr("match x { A=>1, _=>2 }") == "match x {\n    A => 1\n    _ => 2\n}");
    CHECK(expr("(match x { _ => 1 }) + 1") == "(match x {\n    _ => 1\n}) + 1");
}

TEST_CASE("a struct literal where `{` would start a block keeps its parentheses (P0003)") {
    CHECK(fmt("fn f() {\n    if (P { x: 1 }) == p {}\n}") ==
          "fn f() {\n    if (P { x: 1 }) == p {}\n}\n");
    CHECK(fmt("fn f() {\n    while ok(P { x: 1 }) {}\n}") ==
          "fn f() {\n    while ok(P { x: 1 }) {}\n}\n"); // inside a call it needs none
}

TEST_CASE("rule 15: laws, lemmas, spec functions, ghost let and reveal (KEEL-018)") {
    CHECK(fmt("law r(s: seq<u8>):f(s)==s by { reveal f with fuel 2 }") ==
          "law r(s: seq<u8>): f(s) == s\nby {\n    reveal f with fuel 2\n}\n");
    CHECK(fmt("law q( ): true") == "law q(): true\n");
    CHECK(fmt("spec  fn s() -> bool = true") == "spec fn s() -> bool = true\n");
    CHECK(fmt("lemma l(n: u32) requires n > 0 {}") == "lemma l(n: u32)\n    requires n > 0\n{}\n");
    CHECK(fmt("fn f() {\n    ghost let b = x\n    reveal f\n}") ==
          "fn f() {\n    ghost let b = x\n    reveal f\n}\n");
    CHECK(fmt("impl P {\n    law l(): true\n    by {}\n}") ==
          "impl P {\n    law l(): true\n    by {}\n}\n");
}

TEST_CASE("attributes and externs (KEEL-081): one attribute a line, the extern's ABI kept") {
    CHECK(fmt("@export(\"k_one\") fn one() -> u32 = 1") ==
          "@export(\"k_one\")\nfn one() -> u32 = 1\n");
    CHECK(fmt("/// Doc.\n@a\n@b(1,  2)\npub fn f() = 1") ==
          "/// Doc.\n@a\n@b(1, 2)\npub fn f() = 1\n");
    CHECK(fmt("extern   \"C\" fn write(fd: i32, buf: *u8, n: usize) -> isize\n"
              "  ensures result <= n as isize") ==
          "extern \"C\" fn write(fd: i32, buf: *u8, n: usize) -> isize\n"
          "    ensures result <= n as isize\n");
    CHECK(fmt("impl S {\n@export(\"x\")\nfn m(self) = 1\n}") ==
          "impl S {\n    @export(\"x\")\n    fn m(self) = 1\n}\n");
}

TEST_CASE("asm (KEEL-082): operands as written, one space after each comma") {
    CHECK(fmt("trusted fn f(x: u64) {\nasm(\"addq {1}, {0}\",inout(reg)  x, in(\"rcx\") "
              "x,clobber(\"cc\"))\n}") == "trusted fn f(x: u64) {\n    asm(\"addq {1}, {0}\", "
                                          "inout(reg) x, in(\"rcx\") x, clobber(\"cc\"))\n}\n");
}

TEST_CASE("const _ = assert(...) (KEEL-083): its type kept when written") {
    CHECK(fmt("const _ =   assert(size_of::<T>() == 8)") ==
          "const _ = assert(size_of::<T>() == 8)\n");
    CHECK(fmt("const _: () = assert(true)") == "const _: () = assert(true)\n");
    CHECK(fmt("@repr(C)\n@packed\nstruct H {\n    a: u8,\n}") ==
          "@repr(C)\n@packed\nstruct H {\n    a: u8\n}\n");
}
