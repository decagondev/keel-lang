// The newline rule (keel-lexical(7) NEWLINES, KEEL-011): one test case per rule, then the edges.
// `marked(src)` prints the tokens with ` | ` wherever a statement ends.
#include "keel/lex.h"

#include <doctest/doctest.h>

#include <string>
#include <string_view>

using keel::lex::Delim;
using keel::lex::Kind;

namespace {

std::string marked(std::string_view src) {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    const keel::FileId f = sm.add("n.kl", std::string(src));
    const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
    const auto breaks = keel::lex::statement_breaks(tokens);
    std::string out;
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) { // skip Eof
        if (i > 0) {
            out += breaks[i] ? " | " : " ";
        }
        out += tokens[i].text.valid() ? names.str(tokens[i].text)
                                      : keel::lex::spelling(tokens[i].kind);
    }
    return out;
}

} // namespace

TEST_CASE("a newline ends a statement by default") {
    CHECK(marked("let a = 1\nlet b = 2") == "let a = 1 | let b = 2");
    CHECK(marked("f()\ng()") == "f ( ) | g ( )");
    CHECK(marked("x?\ny") == "x ? | y");     // `?` is postfix, so the line is complete
    CHECK(marked("a; b\nc") == "a ; b | c"); // `;` is a token; the newline still ends the line
    CHECK(marked("\n\nfn") == "fn");         // no statement before the first token
}

TEST_CASE("rule 1: the line ends with an operator or opener") {
    for (const std::string_view op :
         {"+",  "-",  "*",   "/",    "%",  "+%", "-%", "*%",  "==",  "!=", "<",   "<=", ">", ">=",
          "&&", "||", "==>", "<==>", "&",  "|",  "^",  "<<",  ">>",  "..", "..=", "as", "=", "+=",
          "-=", "*=", "/=",  "%=",   "&=", "|=", "^=", "<<=", ">>=", ",",  "->",  "=>", ":", "."}) {
        CAPTURE(op);
        CHECK(marked("a " + std::string(op) + "\nb") == "a " + std::string(op) + " b");
    }
    CHECK(marked("f(\na)") == "f ( a )");
    CHECK(marked("[\n1]") == "[ 1 ]");
    CHECK(marked("x {\ny\n}") == "x { y | }"); // after `{` continues; before `}` the statement ends
}

TEST_CASE("rule 2: inside ( ) or [ ] newlines never end a statement") {
    CHECK(marked("let m = max(first\n, second\n)") == "let m = max ( first , second )");
    CHECK(marked("[1\n2\n3]\nx") == "[ 1 2 3 ] | x");
    // The innermost bracket decides: a block inside parentheses still has statements.
    CHECK(marked("f({\na\nb\n})\nc") == "f ( { a | b | } ) | c");
    CHECK(marked("{\n(a\nb)\nc\n}") == "{ ( a b ) | c | }");
}

TEST_CASE("rule 3: the next line starts with a clause keyword, =, . or else") {
    for (const std::string_view kw : {"requires", "ensures", "decreases", "invariant", "effects",
                                      "where", "by", "=", ".", "else"}) {
        CAPTURE(kw);
        CHECK(marked("a\n" + std::string(kw) + " b") == "a " + std::string(kw) + " b");
    }
    CHECK(marked("if ok { a() }\nelse { b() }") == "if ok { a ( ) } else { b ( ) }");
    CHECK(marked("xs\n.len\n.max") == "xs . len . max");
}

TEST_CASE("a leading prefix operator starts a new statement (the documented pitfall)") {
    CHECK(marked("let a = b\n- c") == "let a = b | - c");
    CHECK(marked("let a = b\n* c") == "let a = b | * c");
    CHECK(marked("let a = b\n& c") == "let a = b | & c");
    CHECK(marked("let a = b\n! c") == "let a = b | ! c");
    CHECK(marked("let a = b -\nc") == "let a = b - c");
}

TEST_CASE("a body brace on its own line ends the last contract") {
    CHECK(marked("fn f(x: u32)\n    requires x > 0\n{\n    x\n}") ==
          "fn f ( x : u32 ) requires x > 0 | { x | }");
    CHECK(marked("fn f(x: u32) -> u32\n    requires x > 0\n= x - 1") ==
          "fn f ( x : u32 ) -> u32 requires x > 0 = x - 1");
}

TEST_CASE("comments are trivia: the rule sees the tokens around them") {
    CHECK(marked("a + // more\nb") == "a + b");
    CHECK(marked("a // done\n+ b") == "a | + b");
}

TEST_CASE("DelimTracker: nesting and recovery from unbalanced input") {
    keel::lex::DelimTracker t;
    CHECK(!t.innermost());
    t.step(Kind::LParen);
    t.step(Kind::LBrace);
    CHECK(t.innermost() == Delim::Brace);
    t.step(Kind::RBracket); // no `[` open: ignored
    CHECK(t.depth() == 2);
    t.step(Kind::RParen); // pops back past the unclosed `{` to its `(`
    CHECK(t.depth() == 0);
    t.step(Kind::RBrace); // nothing open: ignored
    CHECK(t.depth() == 0);
    CHECK(marked(")\na") == ") | a");
    CHECK(marked("(}\na") == "( } a"); // `}` matched nothing, so we are still inside ( )
}

TEST_CASE("continues_line: the three rules, directly") {
    CHECK(keel::lex::continues_line(Kind::Plus, Kind::Ident, std::nullopt));
    CHECK(keel::lex::continues_line(Kind::Ident, Kind::Ident, Delim::Paren));
    CHECK(keel::lex::continues_line(Kind::Ident, Kind::Ident, Delim::Bracket));
    CHECK(!keel::lex::continues_line(Kind::Ident, Kind::Ident, Delim::Brace));
    CHECK(keel::lex::continues_line(Kind::Ident, Kind::KwElse, std::nullopt));
    CHECK(!keel::lex::continues_line(Kind::Ident, Kind::Minus, std::nullopt));
    CHECK(!keel::lex::continues_line(Kind::RParen, Kind::LBrace, std::nullopt));
}
