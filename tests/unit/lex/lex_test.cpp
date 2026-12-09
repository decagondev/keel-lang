// Unit tests for keel_lex, one block per section of keel-lexical(7).
#include "keel/lex.h"

#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using keel::lex::Kind;

namespace {

struct Lexed {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    std::vector<keel::lex::Token> tokens;
};

std::unique_ptr<Lexed> run(std::string_view src) {
    auto l = std::make_unique<Lexed>();
    const keel::FileId f = l->sm.add("t.kl", std::string(src));
    l->tokens = keel::lex::lex(f, l->sm.text(f), l->names, l->sink);
    return l;
}

// "kind" or "kind text" for each token but Eof.
std::vector<std::string> toks(std::string_view src) {
    const auto l = run(src);
    std::vector<std::string> out;
    for (const auto& t : l->tokens) {
        if (t.kind == Kind::Eof) {
            break;
        }
        std::string s(keel::lex::spelling(t.kind));
        if (t.text.valid()) {
            s += " " + std::string(l->names.str(t.text));
        }
        out.push_back(s);
    }
    return out;
}

// "CODE lo-hi" for each diagnostic, in report order.
std::vector<std::string> diags(std::string_view src) {
    const auto l = run(src);
    std::vector<std::string> out;
    for (const auto& d : l->sink.reported()) {
        const keel::Span at = d.primary.value_or(keel::Span{}); // lexer diagnostics always have one
        out.push_back(std::string(keel::code_name(d.code)) + " " + std::to_string(at.lo) + "-" +
                      std::to_string(at.hi));
    }
    return out;
}

std::string message(std::string_view src) {
    const auto l = run(src);
    REQUIRE(l->sink.reported().size() == 1);
    return l->sink.reported()[0].message;
}

std::string help(std::string_view src) {
    const auto l = run(src);
    REQUIRE(l->sink.reported().size() == 1);
    return l->sink.reported()[0].help.value_or("");
}

using V = std::vector<std::string>;

} // namespace

TEST_CASE("keywords_match_manual: the keyword table is exactly keel-lexical(7)'s reserved words") {
    std::ifstream in(KEEL_SOURCE_DIR "/manual/keel-lexical.7.md");
    REQUIRE(in);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string page = ss.str();
    const auto at = page.find("Reserved words:\n\n```text\n");
    REQUIRE(at != std::string::npos);
    const auto begin = at + std::string_view("Reserved words:\n\n```text\n").size();
    std::istringstream words(page.substr(begin, page.find("```", begin) - begin));
    std::vector<std::string> manual;
    for (std::string w; words >> w;) {
        manual.push_back(w);
    }
    std::vector<std::string> table(keel::lex::keywords().begin(), keel::lex::keywords().end());
    CHECK(manual == table); // same words, same (alphabetical) order
    for (const auto& w : manual) {
        CHECK(toks(w) == V{w});
    }
}

TEST_CASE("identifiers, keywords and the wildcard") {
    CHECK(toks("fn main _ _x x_1 Foo") ==
          V{"fn", "ident main", "_", "ident _x", "ident x_1", "ident Foo"});
    CHECK(toks("fnord") == V{"ident fnord"});
    CHECK(toks("b") == V{"ident b"}); // b is only a prefix directly before '
    CHECK(toks("bb'a'") == V{"ident bb", "error '", "ident a", "error '"});
}

TEST_CASE("operators: longest match") {
    CHECK(toks("a<==>b") == V{"ident a", "<==>", "ident b"});
    CHECK(toks("<==> ==> == = <= < <<= << <<") ==
          V{"<==>", "==>", "==", "=", "<=", "<", "<<=", "<<", "<<"});
    CHECK(toks("..= .. . ...") == V{"..=", "..", ".", "..", "."});
    CHECK(toks("+% +%= -> => >>= &&& ||") ==
          V{"+%", "+%", "=", "->", "=>", ">>=", "&&", "&", "||"});
    CHECK(toks("()[]{},;:@?!") == V{"(", ")", "[", "]", "{", "}", ",", ";", ":", "@", "?", "!"});
    CHECK(toks("a/b") == V{"ident a", "/", "ident b"});
    CHECK(toks("0..10") == V{"int 0", "..", "int 10"});
}

TEST_CASE("operators at end of file stay inside the file (BUG-0013)") {
    for (const std::string_view src : {"/", "a <", "x ..", "<==", "+%"}) {
        const auto l = run(src);
        CHECK(l->tokens.back().span.lo == src.size());
        CHECK(l->tokens[l->tokens.size() - 2].span.hi == src.size());
    }
}

TEST_CASE("comments and doc comments") {
    CHECK(toks("x // y z\nw") == V{"ident x", "ident w"});
    CHECK(toks("/// doc\nfn") == V{"doc /// doc", "fn"});
    CHECK(toks("//// not doc\nfn") == V{"fn"});
    CHECK(toks("///") == V{"doc ///"});
    CHECK(toks("/// a\r\nfn") == V{"doc /// a", "fn"}); // CR of CR LF is not in the comment
    CHECK(toks("// caf\xC3\xA9 \xE2\x9F\x82") == V{});
    CHECK(diags("// ok \xFF") == V{"L0001 6-7"});
}

TEST_CASE("newlines set nl_before") {
    const auto l = run("a b\nc\r\n\r\nd // x\ne");
    REQUIRE(l->tokens.size() == 6);
    CHECK(!l->tokens[0].nl_before);
    CHECK(!l->tokens[1].nl_before);
    CHECK(l->tokens[2].nl_before);
    CHECK(l->tokens[3].nl_before);
    CHECK(l->tokens[4].nl_before);
    CHECK(!l->tokens[5].nl_before); // Eof directly after e
}

TEST_CASE("source text: BOM, CR, control characters, invalid UTF-8") {
    CHECK(toks("\xEF\xBB\xBF"
               "fn") == V{"fn"});
    CHECK(diags("\xEF\xBB\xBF"
                "fn")
              .empty());
    CHECK(diags("a\rb") == V{"L0001 1-2"});
    CHECK(message("a\rb") == "lone carriage return");
    CHECK(diags("a\x0C"
                "b") == V{"L0001 1-2"});
    CHECK(diags("a\x7F") == V{"L0001 1-2"});
    CHECK(diags("\xFF\xFE x") == V{"L0001 0-2"});   // one run, one diagnostic
    CHECK(diags("\xC0\x80") == V{"L0001 0-2"});     // overlong encoding of NUL
    CHECK(diags("\xED\xA0\x80") == V{"L0001 0-3"}); // surrogate
    CHECK(toks("x\xFFy") == V{"ident x", "error \xFF", "ident y"});
}

TEST_CASE("unexpected characters get specific help") {
    CHECK(message("caf\xC3\xA9") == "unexpected character `\xC3\xA9` (U+00E9)");
    CHECK(help("caf\xC3\xA9").find("ASCII") != std::string::npos);
    CHECK(help("'a").find("b'a'") != std::string::npos);
    CHECK(help("# x").find("//") != std::string::npos);
    CHECK(message("a\xC2\xA0"
                  "b") == "non-breaking space (U+00A0)");
    CHECK(help("\xE2\x80\x9Chi").find('"') != std::string::npos);
    CHECK(message("$$$") == "unexpected character `$`");
    const auto l = run("$$$");
    CHECK(l->sink.reported()[0].notes ==
          V{"followed by 2 more characters that cannot start a token"});
}

TEST_CASE("integer literals: valid forms") {
    CHECK(toks("0 42 0xFF_ff 0o755 0b1010_0101u8 1_000_000usize 0u8 255u8 128i8") ==
          V{"int 0", "int 42", "int 0xFF_ff", "int 0o755", "int 0b1010_0101u8",
            "int 1_000_000usize", "int 0u8", "int 255u8", "int 128i8"});
    CHECK(diags("0 42 0xFF_ff 0o755 0b1010_0101u8 1_000_000usize 0u8 255u8 128i8 "
                "9223372036854775808i64 "
                "18446744073709551615u64 0xFFFF_FFFF_FFFF_FFFFu64 99999999999999999999999999")
              .empty());
    const keel::lex::IntLiteral lit = keel::lex::parse_int("0xFF_ffu16");
    CHECK(lit.base == 16);
    CHECK(lit.digits == "FFff");
    CHECK(lit.suffix == keel::lex::IntSuffix::U16);
    CHECK(keel::lex::parse_int("1_000").digits == "1000");
    CHECK(!keel::lex::parse_int("7").suffix);
}

TEST_CASE("integer literals: each rule has its own message (L0001)") {
    CHECK(message("017") == "integer literal with a leading zero");
    CHECK(message("0X1F") == "integer prefixes are lowercase");
    CHECK(message("0x") == "expected digits after `0x`");
    CHECK(message("0bu8") == "expected digits after `0b`");
    CHECK(message("1__0") == "`_` must be between two digits");
    CHECK(message("0x_FF") == "`_` must be between two digits");
    CHECK(message("1_u8") == "`_` must be between two digits");
    CHECK(message("0b102") == "`2` is not a binary digit");
    CHECK(message("0o8") == "`8` is not an octal digit");
    CHECK(message("5u7") == "unknown integer suffix `u7`");
    CHECK(message("12abc") == "unknown integer suffix `abc`");
    CHECK(diags("0b102") == V{"L0001 4-5"});
    CHECK(diags("x 5u7") == V{"L0001 3-5"});
    CHECK(toks("017 x") == V{"int 017", "ident x"}); // still one Int token
}

TEST_CASE("integer literals: range (L0004)") {
    CHECK(diags("256u8") == V{"L0004 0-5"});
    CHECK(message("256u8") == "`256u8` does not fit `u8`");
    CHECK(diags("129i8") == V{"L0004 0-5"});
    CHECK(diags("65536u16 0x1_0000u16 4294967296u32 18446744073709551616u64") ==
          V{"L0004 0-8", "L0004 9-20", "L0004 21-34", "L0004 35-58"});
    CHECK(diags("9223372036854775809i64") == V{"L0004 0-22"});
    CHECK(diags("99999999999999999999999usize") == V{"L0004 0-28"});
    const auto l = run("200i8");
    CHECK(l->sink.reported()[0].help == "`i8` holds -128..=127");
}

TEST_CASE("string literals and escapes") {
    CHECK(toks(R"("hi\n" "")") == V{R"(str "hi\n")", R"(str "")"});
    CHECK(diags(R"("\n\r\t\0\\\"\'\x7F\u{E9}\u{1F600}\u{10FFFF}")").empty());
    CHECK(keel::lex::decode_string(R"("a\tb\x41\u{E9}\u{1F600}\"\\")") ==
          "a\tbA\xC3\xA9\xF0\x9F\x98\x80\"\\");
    CHECK(keel::lex::decode_string("\"caf\xC3\xA9\"") == "caf\xC3\xA9");
    CHECK(diags("\"tab\there\"").empty());
}

TEST_CASE("invalid escapes (L0003) are kept as written") {
    CHECK(diags(R"("\q")") == V{"L0003 1-3"});
    CHECK(diags(R"("\xFF")") == V{"L0003 1-5"});
    CHECK(diags(R"("\x4")") == V{"L0003 1-4"});
    CHECK(diags(R"("\u{D800}")") == V{"L0003 1-9"});
    CHECK(diags(R"("\u{110000}")") == V{"L0003 1-11"});
    CHECK(diags(R"("\u{}")") == V{"L0003 1-5"});
    CHECK(diags(R"("\u{1234567}")") == V{"L0003 1-12"});
    CHECK(diags(R"("\uE9")") == V{"L0003 1-3"});
    CHECK(diags("\"\\\xC3\xA9\"") == V{"L0003 1-4"}); // the whole é after the backslash
    CHECK(toks(R"("a\qb" x)") == V{R"(str "a\qb")", "ident x"});
}

TEST_CASE("unterminated strings (L0002) end at the end of the line") {
    CHECK(diags("\"abc\nx") == V{"L0002 0-4"});
    CHECK(toks("\"abc\nx") == V{"str \"abc", "ident x"});
    CHECK(diags("\"abc\r\nx") == V{"L0002 0-4"});
    CHECK(diags("\"abc") == V{"L0002 0-4"});
    CHECK(diags("\"abc\\") == V{"L0002 0-5"}); // backslash at end of line: only L0002
    CHECK(diags("\"a\x01"
                "b\"") == V{"L0001 2-3"}); // control character inside a string
}

TEST_CASE("byte literals") {
    CHECK(toks(R"(b'a' b'\n' b'\xFF' b'\'')") ==
          V{"byte b'a'", R"(byte b'\n')", R"(byte b'\xFF')", R"(byte b'\'')"});
    CHECK(diags(R"(b'a' b'\n' b'\xFF' b'\'' b'"')").empty());
    CHECK(keel::lex::decode_byte("b'a'") == 'a');
    CHECK(keel::lex::decode_byte(R"(b'\xFF')") == 0xFF);
    CHECK(keel::lex::decode_byte(R"(b'\'')") == '\'');
    CHECK(diags("b''") == V{"L0004 0-3"});
    CHECK(diags("b'ab'") == V{"L0004 0-5"});
    CHECK(diags("b'\xC3\xA9'") == V{"L0004 2-4"});
    CHECK(diags(R"(b'\u{41}')") == V{"L0003 2-8"});
    CHECK(diags(R"(b'\q')") == V{"L0003 2-4"});
    CHECK(diags("b'a") == V{"L0002 0-3"});
    CHECK(diags("b'") == V{"L0002 0-2"});
    CHECK(diags("b'ab\nx") == V{"L0002 0-4"});
    CHECK(toks("b'ab' x") == V{"byte b'ab'", "ident x"});
}

TEST_CASE("errors never stop the lexer") {
    CHECK(toks("$ fn \"x\n017 b'' \xFF ok") ==
          V{"error $", "fn", "str \"x", "int 017", "byte b''", "error \xFF", "ident ok"});
    CHECK(diags("$ fn \"x\n017 b'' \xFF ok").size() == 5);
}

TEST_CASE("dump: the --dump-tokens line format") {
    const auto l = run("fn main(a,\n b)\n  x \"\x01\"");
    const auto breaks = keel::lex::statement_breaks(l->tokens);
    std::vector<std::string> lines;
    for (std::size_t i = 0; i < l->tokens.size(); ++i) {
        lines.push_back(keel::lex::dump(l->tokens[i], breaks[i], l->sm, l->names));
    }
    CHECK(lines == V{"1:1 fn", "1:4 ident main", "1:8 (", "1:9 ident a", "1:10 ,", "2:2 nl ident b",
                     "2:3 )", "3:3 end ident x", "3:5 str \"\\x01\"", "3:8 eof"});
}

TEST_CASE("in_first_column: a token with nothing before it on its line (KEEL-017)") {
    const auto l = run("fn f()\n  x\ny\n");
    using keel::lex::in_first_column;
    CHECK(in_first_column(l->tokens[0]));  // fn
    CHECK(!in_first_column(l->tokens[1])); // f
    CHECK(!in_first_column(l->tokens[4])); // x, indented
    CHECK(in_first_column(l->tokens[5]));  // y
    // a byte order mark is not text: the first token after it is still in the first column
    CHECK(in_first_column(run("\xEF\xBB\xBF"
                              "fn f()")
                              ->tokens[0]));
}
