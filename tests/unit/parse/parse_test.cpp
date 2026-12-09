// Unit tests for keel_parse (KEEL-012), one block per part of keel-syntax(7)'s W1 subset.
// `tree(src)` prints the AST as an S-expression without positions; `errors(src)` lists diagnostics.
#include "keel/parse.h"

#include "prec_oracle.h"

#include <doctest/doctest.h>

#include <fstream>

#include <memory>
#include <string>
#include <vector>

namespace {

struct Parsed {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const keel::ast::Module* module = nullptr;
};

std::unique_ptr<Parsed> run(std::string_view src) {
    auto p = std::make_unique<Parsed>();
    const keel::FileId f = p->sm.add("t.kl", std::string(src));
    const auto tokens = keel::lex::lex(f, p->sm.text(f), p->names, p->sink);
    p->module = &keel::parse::parse(f, tokens, p->names, p->arena, p->sink);
    return p;
}

// (module (fn f (param a (type u32)) ...)): one parenthesised group per node, children inside.
std::string sexpr(const Parsed& p) {
    std::string out;
    std::size_t open = 0;
    keel::ast::walk(*p.module, p.names, [&](const keel::ast::NodeInfo& n) {
        for (; open > n.depth; --open) {
            out += ")";
        }
        out += open == 0 && out.empty() ? "(" : " (";
        out += n.kind;
        if (!n.label.empty()) {
            out += " " + n.label;
        }
        ++open;
    });
    out.append(open, ')');
    return out;
}

// The tree of the first item's body expression, or of the expression in `fn f() = <src>`.
std::string tree(std::string_view src) {
    const auto p = run(src);
    REQUIRE(p->sink.reported().empty());
    return sexpr(*p);
}
std::string expr_tree(std::string_view e) {
    const std::string full = tree("fn f() = " + std::string(e));
    const std::string prefix = "(module (fn f (body = ";
    REQUIRE(full.starts_with(prefix));
    return full.substr(prefix.size(), full.size() - prefix.size() - 3);
}

// "P0002 1:5 expected ..." for each diagnostic, in report order.
std::vector<std::string> errors(std::string_view src) {
    const auto p = run(src);
    std::vector<std::string> out;
    for (const auto& d : p->sink.reported()) {
        const keel::Span at = d.primary.value_or(keel::Span{});
        const keel::LineCol lc = p->sm.line_col(at.file, at.lo);
        out.push_back(std::string(keel::code_name(d.code)) + " " + std::to_string(lc.line) + ":" +
                      std::to_string(lc.col) + " " + d.message);
    }
    return out;
}

using V = std::vector<std::string>;

} // namespace

TEST_CASE("items: use, fn, pub fn, doc comments") {
    CHECK(tree("use std.io") == "(module (use std.io))");
    CHECK(tree("fn main() {}") == "(module (fn main (body (block))))");
    CHECK(tree("pub fn f() = 1") == "(module (pub fn f (body = (int 1))))");
    CHECK(tree("use a\nfn f() = 1\nfn g() = 2") ==
          "(module (use a) (fn f (body = (int 1))) (fn g (body = (int 2))))");
    CHECK(tree("fn f() = 1; fn g() = 2") ==
          "(module (fn f (body = (int 1))) (fn g (body = (int 2))))");
    const auto p = run("/// Adds.\n/// Really.\nfn f() = 1");
    const keel::ast::Item& item = *p->module->items[0];
    CHECK(p->sm.text(item.doc.file).substr(item.doc.lo, item.doc.len()) ==
          "/// Adds.\n/// Really.");
    CHECK(item.span.lo == item.doc.hi + 1); // the item starts after the doc comment
}

TEST_CASE("signatures: params, return types, contracts") {
    CHECK(tree("fn f(a: u32, b: bool) -> u64 = a") ==
          "(module (fn f (param a (type u32)) (param b (type bool)) (returns (type u64)) (body = "
          "(name a))))");
    CHECK(tree("fn f(a: u32,) = a") == "(module (fn f (param a (type u32)) (body = (name a))))");
    CHECK(tree("fn f(x: std.num.Wide) -> never = x") ==
          "(module (fn f (param x (type std.num.Wide)) (returns (type never)) (body = (name x))))");
    CHECK(tree("fn f() -> () {}") == "(module (fn f (returns (type ())) (body (block))))");
    CHECK(tree("fn f(x: u32) -> u32\n    requires x > 0\n    ensures result < x\n    decreases "
               "x\n= x - 1") == "(module (fn f (param x (type u32)) (returns (type u32)) (requires "
                                "(binary > (name x) (int 0))) "
                                "(ensures (binary < (result) (name x))) (decreases (name x)) (body "
                                "= (binary - (name x) (int 1)))))");
    CHECK(tree("fn f(x: u32)\n    requires x > 0\n{\n    x\n}") ==
          "(module (fn f (param x (type u32)) (requires (binary > (name x) (int 0))) (body (block "
          "(tail (name x))))))");
}

TEST_CASE("statements: let, var, assignment, return, assert, expression") {
    CHECK(
        tree(
            "fn f() {\n let a = 1\n let b: u8 = 2\n let _ = g()\n var c = 3\n c += 1\n c = 0\n}") ==
        "(module (fn f (body (block (let a (int 1)) (let b (type u8) (int 2)) (let _ (call (name "
        "g))) "
        "(var c (int 3)) (assign += (name c) (int 1)) (assign = (name c) (int 0))))))");
}

TEST_CASE("statements: every assignment operator") {
    for (const std::string op :
         {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="}) {
        CAPTURE(op);
        CHECK(tree("fn f() { x " + op + " 1 }") ==
              "(module (fn f (body (block (assign " + op + " (name x) (int 1))))))");
    }
}

TEST_CASE("statements: return, assert, expression statements and the block's value") {
    CHECK(tree("fn f() { return }") == "(module (fn f (body (block (return)))))");
    CHECK(tree("fn f() { return 1 }") == "(module (fn f (body (block (return (int 1))))))");
    CHECK(tree("fn f() {\n return\n}") == "(module (fn f (body (block (return)))))");
    CHECK(tree("fn f() { assert x > 0 }") ==
          "(module (fn f (body (block (assert (binary > (name x) (int 0)))))))");
    CHECK(tree("fn f() { g(); h() }") ==
          "(module (fn f (body (block (expr; (call (name g))) (tail (call (name h)))))))");
    CHECK(tree("fn f() { g(); }") == "(module (fn f (body (block (expr; (call (name g)))))))");
    CHECK(tree("fn f() { s.len = 0 }") ==
          "(module (fn f (body (block (assign = (field len (name s)) (int 0))))))");
}

TEST_CASE("expressions: primaries, calls, fields, if, blocks") {
    CHECK(expr_tree("42") == "(int 42)");
    CHECK(expr_tree("true") == "(bool true)");
    CHECK(expr_tree("\"hi\"") == "(str \"hi\")");
    CHECK(expr_tree("b'a'") == "(byte b'a')");
    CHECK(expr_tree("result") == "(result)");
    CHECK(expr_tree("(a)") == "(paren (name a))");
    CHECK(expr_tree("f()") == "(call (name f))");
    CHECK(expr_tree("f(a, g(b),)") == "(call (name f) (name a) (call (name g) (name b)))");
    CHECK(expr_tree("io.println(s)") == "(call (field println (name io)) (name s))");
    CHECK(expr_tree("u32.MAX") == "(field MAX (name u32))");
    CHECK(expr_tree("f()()") == "(call (call (name f)))");
    CHECK(expr_tree("if c { a } else { b }") ==
          "(if (name c) (block (tail (name a))) (block (tail (name b))))");
    CHECK(expr_tree("if c { a } else if d { b } else { e }") ==
          "(if (name c) (block (tail (name a))) (if (name d) (block (tail (name b))) (block (tail "
          "(name e)))))");
    CHECK(expr_tree("if c { a }") == "(if (name c) (block (tail (name a))))");
    CHECK(expr_tree("{ let a = 1\n a }") == "(block (let a (int 1)) (tail (name a)))");
}

TEST_CASE("precedence: every level binds tighter than the one above it") {
    CHECK(expr_tree("a <==> b || c") == "(binary <==> (name a) (binary || (name b) (name c)))");
    CHECK(expr_tree("a ==> b || c") == "(binary ==> (name a) (binary || (name b) (name c)))");
    CHECK(expr_tree("a || b && c") == "(binary || (name a) (binary && (name b) (name c)))");
    CHECK(expr_tree("a && b == c") == "(binary && (name a) (binary == (name b) (name c)))");
    CHECK(expr_tree("a == b | c") == "(binary == (name a) (binary | (name b) (name c)))");
    CHECK(expr_tree("a | b ^ c") == "(binary | (name a) (binary ^ (name b) (name c)))");
    CHECK(expr_tree("a ^ b & c") == "(binary ^ (name a) (binary & (name b) (name c)))");
    CHECK(expr_tree("a & b << c") == "(binary & (name a) (binary << (name b) (name c)))");
    CHECK(expr_tree("a << b .. c") == "(binary << (name a) (binary .. (name b) (name c)))");
    CHECK(expr_tree("a .. b + c") == "(binary .. (name a) (binary + (name b) (name c)))");
    CHECK(expr_tree("a + b * c") == "(binary + (name a) (binary * (name b) (name c)))");
    CHECK(expr_tree("x & MASK == 0") ==
          "(binary == (binary & (name x) (name MASK)) (int 0))"); // not C
    CHECK(expr_tree("(a + b) * c") == "(binary * (paren (binary + (name a) (name b))) (name c))");
}

TEST_CASE("associativity: left, right for ==>, and chains") {
    CHECK(expr_tree("a - b - c") == "(binary - (binary - (name a) (name b)) (name c))");
    CHECK(expr_tree("a +% b -% c") == "(binary -% (binary +% (name a) (name b)) (name c))");
    CHECK(expr_tree("a ==> b ==> c") == "(binary ==> (name a) (binary ==> (name b) (name c)))");
    CHECK(expr_tree("a < b") == "(binary < (name a) (name b))");
    CHECK(expr_tree("lo <= i < hi") == "(chain <= < (name lo) (name i) (name hi))");
    CHECK(expr_tree("a == b != c <= d") == "(chain == != <= (name a) (name b) (name c) (name d))");
    CHECK(expr_tree("lo <= i + 1 < hi && ok") ==
          "(binary && (chain <= < (name lo) (binary + (name i) (int 1)) (name hi)) (name ok))");
}

TEST_CASE("newlines: the rule from keel-lexical(7) decides where expressions end") {
    CHECK(tree("fn f() {\n let a = b +\n   c\n}") ==
          "(module (fn f (body (block (let a (binary + (name b) (name c)))))))");
    // The documented pitfall: a line starting with `-` is a new statement, `-c`.
    CHECK(tree("fn f() {\n let a = b\n - c\n}") ==
          "(module (fn f (body (block (let a (name b)) (tail (unary - (name c)))))))");
    CHECK(errors("fn f() {\n let a = b\n as u8\n}") ==
          V{"P0001 3:2 expected an expression, found `as`"});
    CHECK(tree("fn f() {\n let a = b as\n   u8\n}") ==
          "(module (fn f (body (block (let a (cast (name b) (type u8)))))))");
    CHECK(tree("fn f() {\n let a = b\n [0]\n}") ==
          "(module (fn f (body (block (let a (name b)) (tail (array (int 0)))))))"); // a new
                                                                                     // statement,
                                                                                     // not an index
    CHECK(tree("fn f() {\n f\n (x)\n}") ==
          "(module (fn f (body (block (expr (name f)) (tail (paren (name x)))))))");
    CHECK(tree("fn f() {\n xs\n   .len\n}") ==
          "(module (fn f (body (block (tail (field len (name xs)))))))");
    CHECK(tree("fn f() {\n if c { a }\n else { b }\n}") ==
          "(module (fn f (body (block (tail (if (name c) (block (tail (name a))) (block (tail "
          "(name b)))))))))");
    CHECK(tree("fn f() {\n g(a,\n   b)\n}") ==
          "(module (fn f (body (block (tail (call (name g) (name a) (name b)))))))");
}

TEST_CASE("prefix operators, casts, indexing and ? (KEEL-013)") {
    CHECK(expr_tree("-x") == "(unary - (name x))");
    CHECK(expr_tree("!ok") == "(unary ! (name ok))");
    CHECK(expr_tree("*p") == "(unary * (name p))");
    CHECK(expr_tree("&x") == "(unary & (name x))");
    CHECK(expr_tree("&mut x") == "(unary &mut (name x))");
    CHECK(expr_tree("x as u64") == "(cast (name x) (type u64))");
    CHECK(expr_tree("a[i]") == "(index (name a) (name i))");
    CHECK(expr_tree("a[i..j]") == "(index (name a) (binary .. (name i) (name j)))");
    CHECK(expr_tree("a[i][j]") == "(index (index (name a) (name i)) (name j))");
    CHECK(expr_tree("f(x)?") == "(try (call (name f) (name x)))");
    CHECK(expr_tree("-128i8") == "(unary - (int 128i8))");
    const auto p = run("fn f() = &mut a[i]");
    const auto& u = keel::ast::as<keel::ast::UnaryExpr>(
        *keel::ast::as<keel::ast::FnItem>(*p->module->items[0]).body);
    CHECK(u.op_span.len() == 4); // `&mut` is one operator spanning both tokens
}

TEST_CASE("prefix, cast and postfix errors") {
    CHECK(errors("fn f() = -") == V{"P0001 1:11 expected an expression, found end of file"});
    CHECK(errors("fn f() = x as") == V{"P0002 1:14 expected a type, found end of file"});
    CHECK(errors("fn f() = x as 5") == V{"P0002 1:15 expected a type, found `5`"});
    CHECK(errors("fn f() = a[i") == V{"P0002 1:13 expected `]`, found end of file"});
    CHECK(errors("fn f() = &&x") == V{"P0001 1:10 expected an expression, found `&&`"});
    // expr() is level 1, so 255 prefix operators fit and the 256th (column 9 + 256) trips the
    // limit.
    CHECK(errors("fn f() = " + std::string(100000, '-') + "x") ==
          V{"P0006 1:265 nested more than 256 levels deep"});
}

// One line of Inputs/precedence.kl: no diagnostics, and the same grouping as the model.
void check_against_model(const std::string& line) {
    const std::string text = line.substr(line.find("= ") + 2);
    CAPTURE(text);
    const prec_oracle::Result want = prec_oracle::expect(text);
    const auto p = run(line);
    CHECK(p->sink.reported().empty());
    CHECK(!want.p0005);
    const auto& fn = keel::ast::as<keel::ast::FnItem>(*p->module->items[0]);
    CHECK(keel::ast::parenthesize(*fn.body, p->names) == want.grouping);
}

TEST_CASE("every precedence level pair matches the model (keel-syntax(7) PRECEDENCE)") {
    std::ifstream in(KEEL_SOURCE_DIR "/tests/regress/parse/Inputs/precedence.kl");
    REQUIRE(in);
    std::size_t checked = 0;
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("fn ")) {
            check_against_model(line);
            ++checked;
        }
    }
    CHECK(checked == 213);
}

TEST_CASE("W2: loops, clauses, break and continue (KEEL-016)") {
    CHECK(tree("fn f() {\n    while i < n\n        invariant i <= n\n        decreases n - i\n    "
               "{\n        i += 1\n    }\n}") ==
          "(module (fn f (body (block (while (binary < (name i) (name n)) (invariant (binary <= "
          "(name i) (name n))) "
          "(decreases (binary - (name n) (name i))) (block (assign += (name i) (int 1))))))))");
    CHECK(tree("fn f() {\n    for i in 0..n { break }\n}") ==
          "(module (fn f (body (block (for i (binary .. (int 0) (name n)) (block (break)))))))");
    CHECK(tree("fn f() { while true { continue } }") ==
          "(module (fn f (body (block (while (bool true) (block (continue)))))))");
    CHECK(errors("fn f() {\n    while c\n        requires x\n    {}\n}") ==
          V{"P0004 3:9 `requires` on a loop: loops take `invariant` and `decreases`; contracts "
            "belong to functions"});
    CHECK(errors("fn f() { for 1 in r {} }") ==
          V{"P0002 1:14 expected a loop variable, found `1`"});
    CHECK(errors("fn f() { for i of r {} }") == V{"P0002 1:16 expected `in`, found `of`"});
}

TEST_CASE("W2: types, const items, arrays, old, quantifiers (KEEL-016)") {
    CHECK(tree("fn f(a: &[u32], b: &mut u64, c: [u8; 4]) = a") ==
          "(module (fn f (param a (type & (type [] (type u32)))) (param b (type &mut (type u64))) "
          "(param c (type [;] (type u8) (int 4))) (body = (name a))))");
    CHECK(tree("const N: u32 = 64") == "(module (const N (type u32) (int 64)))");
    CHECK(tree("pub const N: u32 = 1 + 2") ==
          "(module (pub const N (type u32) (binary + (int 1) (int 2))))");
    CHECK(expr_tree("[1, 2, 3]") == "(array (int 1) (int 2) (int 3))");
    CHECK(expr_tree("[]") == "(array)");
    CHECK(expr_tree("[0; 64]") == "(repeat (int 0) (int 64))");
    CHECK(expr_tree("old(*x) + 1") == "(binary + (old (unary * (name x))) (int 1))");
    CHECK(expr_tree("forall i in 0..n: a[i] > 0 && ok") ==
          "(forall i (binary .. (int 0) (name n)) (binary && (binary > (index (name a) (name i)) "
          "(int 0)) (name ok)))");
    CHECK(
        expr_tree("exists (x: int, y: u32): x > y") ==
        "(exists (typed) (param x (type int)) (param y (type u32)) (binary > (name x) (name y)))");
    CHECK(expr_tree("forall i in r @trigger(f(i)): f(i)") ==
          "(forall i (name r) (trigger (call (name f) (name i))) (call (name f) (name i)))");
    CHECK(expr_tree("ok && forall i in r: p") ==
          "(binary && (name ok) (forall i (name r) (name p)))");
    CHECK(errors("fn f() = forall in r: p") ==
          V{"P0002 1:17 expected a variable or `(`, found `in`"});
    CHECK(errors("fn f() = old x") == V{"P0002 1:14 expected `(` after `old`, found `x`"});
}

TEST_CASE("W3: struct, enum, type, impl and test items, self, type arguments (KEEL-017)") {
    CHECK(tree("struct P {\n    pub x: u32\n    y: Option<u8>\n} invariant x > 0") ==
          "(module (struct P (pub field x (type u32)) (field y (type Option<> (type u8))) "
          "(invariant (binary > (name x) (int 0)))))");
    CHECK(tree("enum S { A, B(u32, &[u8]) }") ==
          "(module (enum S (variant A) (variant B (type u32) (type & (type [] (type u8))))))");
    CHECK(tree("pub type Port = u16 where self >= 1024") ==
          "(module (pub type Port (type u16) (where (binary >= (self) (int 1024)))))");
    CHECK(
        tree("impl Show for P {\n    fn f(&self) = self.x\n\n    fn g(&mut self, v: u32) {}\n}") ==
        "(module (impl Show (type P) (fn f (param &self) (body = (field x (self)))) (fn g "
        "(param &mut self) (param v (type u32)) (body (block)))))");
    CHECK(tree("test \"adds\" {\n    assert 1 + 1 == 2\n}") ==
          "(module (test \"adds\" (block (assert (binary == (binary + (int 1) (int 1)) (int "
          "2))))))");
    // `>>` closes two levels of type arguments
    CHECK(tree("fn f(self) -> Map<u8, Option<u64>> = self") ==
          "(module (fn f (param self) (returns (type Map<> (type u8) (type Option<> (type u64)))) "
          "(body = (self))))");
    // a line break separates fields even after the `>` of type arguments
    CHECK(errors("struct P {\n    x: Option<u8>\n    y: u8\n}\nfn g() {}").empty());
    CHECK(errors("test name {}") ==
          V{"P0002 1:6 expected the test's name as a string, found `name`"});
    CHECK(errors("enum E { A, 1 }") == V{"P0002 1:13 expected a variant name or `}`, found `1`"});
}

TEST_CASE("W3: struct literals, match and patterns, casts take a plain path (KEEL-017)") {
    CHECK(expr_tree("P { x: 1, y: g(2) }.x") ==
          "(field x (struct-lit P (field x (int 1)) (field y (call (name g) (int 2)))))");
    CHECK(expr_tree("match s {\n    A.B => 0\n    C(x, _) if x > 0 => x\n    P { x, y: 0 } => 1\n"
                    "    -1..=9 => 2\n    \"s\" => 3\n}") ==
          "(match (name s) (arm (pattern A.B) (int 0)) (arm (pattern C() (pattern x) (pattern _)) "
          "(guard (binary > (name x) (int 0))) (name x)) (arm (pattern P{} (field x) (field y "
          "(pattern literal (int 0)))) (int 1)) (arm (pattern ..= (unary - (int 1)) (int 9)) (int "
          "2)) (arm (pattern literal (str \"s\")) (int 3)))");
    CHECK(expr_tree("x as u8 < y") == "(binary < (cast (name x) (type u8)) (name y))");
    CHECK(errors("fn f() = match x {\n    && => 1\n    _ => 2\n}") ==
          V{"P0002 2:5 expected a pattern, found `&&`"});
}

TEST_CASE("P0001: expected an expression") {
    CHECK(errors("fn f() = ") == V{"P0001 1:9 expected an expression, found end of file"});
    CHECK(errors("fn f() = 1 +") == V{"P0001 1:13 expected an expression, found end of file"});
    CHECK(errors("fn f() { let a = ) }") == V{"P0001 1:18 expected an expression, found `)`"});
    CHECK(errors("fn f() = g(,)") == V{"P0001 1:12 expected an expression, found `,`"});
}

TEST_CASE("P0002: expected token, with every acceptable token listed") {
    CHECK(errors("fn (") == V{"P0002 1:4 expected a function name, found `(`"});
    CHECK(errors("fn f") == V{"P0002 1:5 expected `(`, found end of file"});
    CHECK(errors("fn f(a u32) = a") == V{"P0002 1:8 expected `:`, found `u32`"});
    CHECK(errors("fn f(a: u32 b: u32) = a") == V{"P0002 1:13 expected `,` or `)`, found `b`"});
    CHECK(errors("fn f()\nfn g() = 1") ==
          V{"P0002 1:7 expected `->`, a contract, `=` or `{`, found end of line"});
    CHECK(errors("fn f() -> u32\nfn g() = 1") ==
          V{"P0002 1:14 expected a contract, `=` or `{`, found end of line"});
    CHECK(errors("fn f() -> 5 = 1") == V{"P0002 1:11 expected a type, found `5`"});
    CHECK(errors("fn f() { let a = 1 let b = 2 }") ==
          V{"P0002 1:20 expected `;` or a new line, found `let`"});
    CHECK(errors("fn f() { let = 1 }") == V{"P0002 1:14 expected a name or `_`, found `=`"});
    CHECK(errors("fn f() { var _ = 1 }") == V{"P0002 1:14 expected a name, found `_`"});
    CHECK(errors("fn f() { let a 1 }") == V{"P0002 1:16 expected `:` or `=`, found `1`"});
    CHECK(errors("fn f() = 1 fn g() = 2") ==
          V{"P0002 1:12 expected a new line after the item, found `fn`"});
    CHECK(errors("let x = 1") ==
          V{"P0002 1:1 expected an item (`fn`, `spec`, `lemma`, `law`, `const`, `extern`, "
            "`use`, `struct`, `enum`, `type`, `trait`, `impl` or `test`), found `let`"});
    CHECK(errors("pub use a") == V{"P0002 1:5 expected `fn`, `spec`, `lemma`, `law`, `const`, "
                                   "`extern`, `struct`, `enum`, `type` or `trait`, found `use`"});
    // A line ending in `.` continues (rule 1), so the next token really is `fn`; recovery resumes
    // there.
    CHECK(errors("use a.\nfn f() = 1") == V{"P0002 1:7 expected a name, found end of line"});
    CHECK(tree("use a\nfn f() = 1").find("fn f") != std::string::npos);
    CHECK(sexpr(*run("use a.\nfn f() = 1")).find("(fn f") != std::string::npos);
    CHECK(errors("fn f() = a.5") == V{"P0002 1:12 expected a field or method name, found `5`"});
    CHECK(errors("fn f() = (a") == V{"P0002 1:12 expected `)`, found end of file"});
    const auto unclosed = run("fn f() {\n  let a = 1\n");
    REQUIRE(unclosed->sink.reported().size() == 1);
    CHECK(unclosed->sink.reported()[0].message == "expected `}`, found end of file");
    CHECK(unclosed->sink.reported()[0].labels.at(0).text == "this block is not closed");
}

TEST_CASE("P0004: contract in the wrong position") {
    CHECK(
        errors("fn f() = 1\nrequires true") ==
        V{"P0004 2:1 `requires` after the body: contracts go between the signature and the body"});
    CHECK(
        errors("fn f() { requires x }") ==
        V{"P0004 1:10 `requires` inside a block: contracts go between the signature and the body"});
    CHECK(errors("fn f()\n    invariant x\n= 1") ==
          V{"P0004 2:5 `invariant` belongs to loops and structs, not functions"});
}

TEST_CASE("P0005: non-associative operators combined without parentheses") {
    CHECK(errors("fn f() = a <==> b <==> c") ==
          V{"P0005 1:19 `<==>` cannot be combined with `==>` or `<==>` without parentheses"});
    CHECK(errors("fn f() = a ==> b <==> c") ==
          V{"P0005 1:18 `<==>` cannot be combined with `==>` or `<==>` without parentheses"});
    CHECK(errors("fn f() = a <==> b ==> c") ==
          V{"P0005 1:12 `<==>` cannot be combined with `==>` or `<==>` without parentheses"});
    CHECK(errors("fn f() = a .. b .. c") ==
          V{"P0005 1:17 ranges cannot be chained without parentheses"});
    CHECK(errors("fn f() = (a <==> b) <==> c").empty());
    CHECK(errors("fn f() = a <==> (b ==> c)").empty());
}

TEST_CASE("an operator node starts at its first operand, even an empty error (PARSE-002)") {
    const auto p = run("fn x=\n<");
    const auto& fn = keel::ast::as<keel::ast::FnItem>(*p->module->items[0]);
    const auto& lt = keel::ast::as<keel::ast::BinaryExpr>(*fn.body);
    CHECK(lt.span.lo == lt.lhs->span.lo);
    CHECK(lt.span.lo <= lt.op_span.lo);
    const auto q = run("fn _fn { else /// d\nif ");
    const auto& body = keel::ast::as<keel::ast::BlockExpr>(
        *keel::ast::as<keel::ast::FnItem>(*q->module->items[0]).body);
    const auto& stmt = keel::ast::as<keel::ast::ExprStmt>(*body.stmts[0]);
    CHECK(stmt.span.lo == stmt.expr->span.lo); // an expression statement starts at its expression
}

TEST_CASE("P0006: deep nesting is reported once, without exhausting the stack") {
    const std::string deep =
        "fn f() = " + std::string(100000, '(') + "1" + std::string(100000, ')');
    CHECK(errors(deep) == V{"P0006 1:266 nested more than 256 levels deep"});
    const std::string blocks = "fn f() " + std::string(5000, '{') + std::string(5000, '}');
    CHECK(errors(blocks).size() == 1);
    std::string chain = "fn f() = if a { 1 }";
    for (int i = 0; i < 5000; ++i) {
        chain += " else if a { 1 }";
    }
    CHECK(errors(chain).size() == 1);
    CHECK(errors("fn f() = " + std::string(200, '(') + "1" + std::string(200, ')')).empty());
}

namespace {
std::string help_for(std::string_view src) {
    const auto p = run(src);
    REQUIRE(p->sink.reported().size() == 1);
    return p->sink.reported()[0].help.value_or("");
}
} // namespace

TEST_CASE("misspelled keywords get a did-you-mean hint (KEEL-015)") {
    CHECK(help_for("fn f()\n    require x\n= 1") == "did you mean `requires`?");     // deletion
    CHECK(help_for("fn f()\n    ensuers x\n= 1") == "did you mean `ensures`?");      // swap
    CHECK(help_for("fn f()\n    decreasesx x\n= 1") == "did you mean `decreases`?"); // insertion
    CHECK(help_for("fun f() = 1") == "did you mean `fn`?");                          // replacement
    CHECK(help_for("fn f() {\n    lte x = 1\n}") == "did you mean `let`?");
    CHECK(help_for("fn f() {\n    asert x\n}") == "did you mean `assert`?");
    CHECK(help_for("fn f()\n    request x\n= 1").empty()); // two edits away: no guess
}

TEST_CASE("has_errors: later stages can skip a broken item whole (KEEL-015)") {
    const auto p = run("fn ok() = 1\nfn bad() = (\nfn fine() { let a = 1 }");
    REQUIRE(p->module->items.size() == 3);
    CHECK(!keel::ast::has_errors(*p->module->items[0], p->names));
    CHECK(keel::ast::has_errors(*p->module->items[1], p->names));
    CHECK(!keel::ast::has_errors(*p->module->items[2], p->names));
}

TEST_CASE("one mistake gives one diagnostic, and lexer errors are not repeated") {
    CHECK(errors("fn f() = $").size() == 1); // only L0001
    CHECK(errors("fn f() {\n  let a = )\n  let b = 2\n}").size() == 1);
    CHECK(errors("fn f(a u32, b u32) = a").size() == 2); // two separate mistakes
    // A new statement starts loud again: two mistakes in two statements are both reported.
    CHECK(errors("fn f() {\n    let = 1\n    var b 2\n}").size() == 2);
    // A bad token at the start of a line: recovery skips it (progress) and reports it once.
    CHECK(errors("fn f() {\n  )\n  let a = 1\n}") ==
          V{"P0001 2:3 expected an expression, found `)`"});
    CHECK(errors("fn f() {\n  requires x\n}").size() == 1);
}

TEST_CASE("P0003: a struct literal where `{` starts a block needs parentheses (KEEL-017)") {
    const std::string msg = " a struct literal here needs parentheses";
    CHECK(errors("fn f() {\n    if P { x: 1 } == p {}\n}") == V{"P0003 2:8" + msg});
    CHECK(errors("fn f() {\n    while P { x: 1 }.ok {}\n}") == V{"P0003 2:11" + msg});
    CHECK(errors("fn f() = match P { x: 1 } {}") == V{"P0003 1:16" + msg});
    CHECK(errors("fn f() {\n    if (P { x: 1 }) == p {}\n    let q = P { x: 1 }\n}").empty());
    CHECK(help_for("fn f() {\n    if P { x: 1 } == p {}\n}") ==
          "write `(Path { ... })`: without them `{` starts the block");
}

TEST_CASE("an impl's items are indented: one in the first column ends it, with one message") {
    CHECK(errors("impl P {\nfn f() {}\n}") ==
          V{"P0002 2:1 expected `}` to close the impl, found `fn`"});
    CHECK(help_for("impl P {\nfn f() {}\n}") ==
          "indent the impl's items, or close the impl with `}` before this item");
    CHECK(errors("impl P {\n    fn f() {}\n\nfn g() {}").size() == 1); // a lost `}`: one message
}

TEST_CASE("W3: spec fn, lemma, law with a proof, ghost let, reveal (KEEL-018)") {
    CHECK(tree("spec fn sorted(a: &[u32]) -> bool =\n    forall i in 1..a.len: a[i - 1] <= a[i]") ==
          "(module (spec fn sorted (param a (type & (type [] (type u32)))) (returns (type bool)) "
          "(body = (forall i (binary .. (int 1) (field len (name a))) (binary <= (index (name a) "
          "(binary - (name i) (int 1))) (index (name a) (name i)))))))");
    CHECK(tree("lemma l(n: u32)\n    requires n > 0\n{}") ==
          "(module (lemma l (param n (type u32)) (requires (binary > (name n) (int 0))) (body "
          "(block))))");
    CHECK(tree("pub spec lemma m() {}") == "(module (pub spec lemma m (body (block))))");
    // `by` starts the line after the rule (keel-fmt(1) rule 15) and still belongs to the law
    CHECK(tree("law r(s: seq<u8>): f(s) == s\nby {\n    reveal f with fuel 2\n}") ==
          "(module (law r (param s (type seq<> (type u8))) (binary == (call (name f) (name s)) "
          "(name s)) (by (block (reveal f fuel 2)))))");
    CHECK(tree("law q(): true") == "(module (law q (bool true)))");
    CHECK(tree("fn f() {\n    ghost let b: u64 = x\n    reveal std.seq.reverse\n}") ==
          "(module (fn f (body (block (ghost let b (type u64) (name x)) (reveal "
          "std.seq.reverse)))))");
    CHECK(errors("spec x() {}") == V{"P0002 1:6 expected `fn` or `lemma`, found `x`"});
    CHECK(errors("spec\nfn f() {}") == V{"P0002 1:5 expected `fn` or `lemma`, found end of line"});
    CHECK(errors("fn f() {\n    ghost var x = 1\n}") ==
          V{"P0002 2:11 expected `let` after `ghost`, found `var`"});
    CHECK(errors("fn f() {\n    reveal f with 2\n}") ==
          V{"P0002 2:19 expected `fuel` and a number, found `2`"});
    CHECK(errors("law (): true") == V{"P0002 1:5 expected a law name, found `(`"});
}
