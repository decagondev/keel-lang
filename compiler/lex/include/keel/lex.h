// keel/lex.h: the public interface of keel_lex, and the only header other libraries may include.
// Responsibility: Lexer: UTF-8 source to tokens, including the newline rule.
// Design: docs/architecture/02-lexer.md · Spec: manual/keel-lexical.7.md · Implemented by:
// KEEL-010, KEEL-011
#pragma once

#include "keel/diag.h"
#include "keel/support.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace keel::lex {

// Reserved words, exactly the list in keel-lexical(7) (checked by `keywords_match_manual`).
// NOLINTBEGIN(cppcoreguidelines-macro-usage)
// clang-format off: hand-laid tables (clang-format does not reflow them stably at column 100)
#define KEEL_LEX_KEYWORDS(X)                                                                       \
    X(KwAs, "as") X(KwAsm, "asm") X(KwAssert, "assert") X(KwAssume, "assume")                      \
    X(KwBreak, "break") X(KwBy, "by") X(KwConst, "const") X(KwContinue, "continue")                \
    X(KwDecreases, "decreases") X(KwEffects, "effects") X(KwElse, "else")                          \
    X(KwEnsures, "ensures") X(KwEnum, "enum") X(KwExists, "exists") X(KwExtern, "extern")          \
    X(KwFalse, "false") X(KwFn, "fn") X(KwFor, "for") X(KwForall, "forall") X(KwFuel, "fuel")      \
    X(KwGhost, "ghost") X(KwIf, "if") X(KwImpl, "impl") X(KwIn, "in")                              \
    X(KwInvariant, "invariant") X(KwLaw, "law") X(KwLemma, "lemma") X(KwLet, "let")                \
    X(KwLoop, "loop") X(KwMatch, "match") X(KwMut, "mut") X(KwNever, "never") X(KwOld, "old")      \
    X(KwPub, "pub") X(KwRequires, "requires") X(KwResult, "result") X(KwReturn, "return")          \
    X(KwReveal, "reveal") X(KwSelf, "self") X(KwSpec, "spec") X(KwStruct, "struct")                \
    X(KwTest, "test") X(KwTrait, "trait") X(KwTrue, "true") X(KwTrusted, "trusted")                \
    X(KwType, "type") X(KwUse, "use") X(KwVar, "var") X(KwWhere, "where") X(KwWhile, "while")      \
    X(KwWith, "with")

// Operators and delimiters. The lexer takes the longest match (keel-lexical(7)).
#define KEEL_LEX_PUNCT(X)                                                                          \
    X(Plus, "+") X(Minus, "-") X(Star, "*") X(Slash, "/") X(Percent, "%") X(PlusWrap, "+%")        \
    X(MinusWrap, "-%") X(StarWrap, "*%") X(EqEq, "==") X(NotEq, "!=") X(Lt, "<") X(LtEq, "<=")     \
    X(Gt, ">") X(GtEq, ">=") X(AndAnd, "&&") X(OrOr, "||") X(Bang, "!") X(Implies, "==>")          \
    X(Iff, "<==>") X(Amp, "&") X(Pipe, "|") X(Caret, "^") X(Shl, "<<") X(Shr, ">>") X(Eq, "=")     \
    X(PlusEq, "+=") X(MinusEq, "-=") X(StarEq, "*=") X(SlashEq, "/=") X(PercentEq, "%=")           \
    X(AmpEq, "&=") X(PipeEq, "|=") X(CaretEq, "^=") X(ShlEq, "<<=") X(ShrEq, ">>=")                \
    X(Arrow, "->") X(FatArrow, "=>") X(Dot, ".") X(DotDot, "..") X(DotDotEq, "..=")                \
    X(ColonColon, "::") X(Colon, ":") X(Comma, ",") X(Semi, ";") X(At, "@") X(Question, "?")       \
    X(LParen, "(")                                                                                 \
    X(RParen, ")") X(LBracket, "[") X(RBracket, "]") X(LBrace, "{") X(RBrace, "}")

// Tokens that carry text. Spelling is what --dump-tokens prints.
#define KEEL_LEX_TEXT(X)                                                                           \
    X(Ident, "ident") X(Int, "int") X(Str, "str") X(Byte, "byte") X(Doc, "doc")                    \
    X(Underscore, "_") X(Error, "error") X(Eof, "eof")

// clang-format on
#define KEEL_LEX_ENUM(name, spelling) name,
enum class Kind : std::uint8_t {
    KEEL_LEX_KEYWORDS(KEEL_LEX_ENUM) KEEL_LEX_PUNCT(KEEL_LEX_ENUM) KEEL_LEX_TEXT(KEEL_LEX_ENUM)
};
#undef KEEL_LEX_ENUM
// NOLINTEND(cppcoreguidelines-macro-usage)

struct Token {
    Kind kind = Kind::Eof;
    Span span;
    Symbol text;            // source text for Ident, Int, Str, Byte, Doc, Error; invalid otherwise
    bool nl_before = false; // a newline preceded this token (the newline rule, KEEL-011)
    bool first_column = false; // nothing, not even a space, precedes it on its line (KEEL-017)
    friend bool operator==(const Token&, const Token&) = default;
};

// Lexes `src` (the text of `file`). Always returns the whole stream, ending with Eof; errors go to
// `diags` and become Error tokens or are kept in the literal (recovery: keel-lexical(7)).
[[nodiscard]] std::vector<Token> lex(FileId file, std::string_view src, Interner& names,
                                     DiagSink& diags);

// A `//` comment (not a `///` doc comment, which is a token): trivia to the parser, kept by
// keel fmt (keel-fmt(1) rule 16, KEEL-100). `own_line`: only blanks before it on its line.
struct Comment {
    Span span; // from `//` to the end of the line, without the newline
    bool own_line = false;
};
// The comments of `src`, in order. Lexes it again; its errors are lex()'s to report.
[[nodiscard]] std::vector<Comment> comments(FileId file, std::string_view src);

[[nodiscard]] std::string_view spelling(Kind kind); // "fn", "+=", "ident"
[[nodiscard]] std::optional<Kind> keyword(std::string_view word);
[[nodiscard]] std::span<const std::string_view> keywords();
[[nodiscard]] bool has_text(Kind kind); // true when Token::text is set

// False for a Str or Byte token the lexer reported as unterminated (L0002); true otherwise. Lets
// the parser treat what follows as fallout of that error instead of reporting it again (KEEL-015).
[[nodiscard]] bool literal_closed(Kind kind, std::string_view token_text);

// Literal decoders. They expect the text of a token that lexed without diagnostics.
[[nodiscard]] std::string decode_string(std::string_view token_text); // "a\n" -> bytes
[[nodiscard]] std::uint8_t decode_byte(std::string_view token_text);  // b'\n' -> 10

enum class IntSuffix : std::uint8_t { U8, U16, U32, U64, Usize, I8, I16, I32, I64, Isize };
struct IntLiteral {
    unsigned base = 10;
    std::string digits; // without prefix, underscores and suffix; arbitrary length
    std::optional<IntSuffix> suffix;
};
[[nodiscard]] IntLiteral parse_int(std::string_view token_text);

// ---- The newline rule (keel-lexical(7) NEWLINES, KEEL-011). The only implementation: the parser,
// fmt and the LSP call these and never read Token::nl_before themselves (law NL-002).

enum class Delim : std::uint8_t { Paren, Bracket, Brace };

// True when a newline between `prev` and `next` does NOT end a statement, given the innermost open
// delimiter at that point (nullopt at top level).
[[nodiscard]] bool continues_line(Kind prev, Kind next, std::optional<Delim> innermost);

// Tracks open delimiters across a token stream. A closer pops back to its matching opener if one is
// open, and is otherwise ignored, so unbalanced input never derails the rule.
class DelimTracker {
  public:
    void step(Kind kind);
    [[nodiscard]] std::optional<Delim> innermost() const;
    [[nodiscard]] std::size_t depth() const noexcept { return open_.size(); }

  private:
    std::vector<Delim> open_;
};

// Item keywords (fn pub use const struct enum type trait impl law lemma extern test). A line that
// starts with one closes any open brackets before it (keel-lexical(7) NEWLINES, "Items always start
// fresh"), so an unclosed `(` cannot swallow the rest of a file.
[[nodiscard]] bool is_item_keyword(Kind kind);
// True when `token` is the first token on its line. The only sanctioned way for code outside
// keel_lex to ask about line starts (NL-002); statement ends are statement_breaks' business.
[[nodiscard]] bool begins_line(const Token& token);
// The token starts its line in the first column. keel-fmt puts top-level items there and indents
// the items of an impl; the parser uses this only in recovery (keel-errors(7)), never to accept or
// reject a correct program.
[[nodiscard]] bool in_first_column(const Token& token);
[[nodiscard]] inline bool starts_item_line(const Token& token) {
    return begins_line(token) && is_item_keyword(token.kind);
}

// breaks[i] is true when a statement ends between tokens i-1 and i (always false for i == 0).
[[nodiscard]] std::vector<bool> statement_breaks(std::span<const Token> tokens);

// One line of `keel check --dump-tokens`: `line:col [nl |end ]kind[ text]`, where `end` marks a
// newline that ends a statement (`statement_break`) and `nl` one that does not.
[[nodiscard]] std::string dump(const Token& token, bool statement_break, const SourceMap& sources,
                               const Interner& names);

} // namespace keel::lex
