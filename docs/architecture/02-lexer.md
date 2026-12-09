---
title: Lexer
section: architecture
summary: Turns bytes into tokens, including the newline-terminates-statement rule.
---

# Lexer

**Input:** UTF-8 source text and a `FileId`. **Output:** `std::vector<Token>` plus diagnostics. The lexer is a hand-written single-pass state machine. No generator is used: hand-written lexers give better errors and are easy to fuzz.

## 1. Token

```cpp
struct Token {
    Kind   kind;      // enum class: keywords, punctuation, Ident, Int, Str, Byte, Doc, Underscore, Error, Eof
    Span   span;      // byte range in file
    Symbol text;      // source text of identifiers, literals, doc comments, errors; invalid otherwise
    bool   nl_before; // a newline preceded this token
};
```

`nl_before` is how statement termination works. The lexer does **not** insert semicolon tokens. The parser asks "does a newline separate these two tokens?" This keeps the lexer context-free and moves the one grammar-dependent decision into the parser, where the context is known.

## 2. Token classes

| Class | Examples |
|---|---|
| Keywords | `assert assume mut fn let var if else while for loop in match return break continue struct enum type trait impl use pub const law spec ghost lemma trusted extern asm requires ensures invariant decreases forall exists old result self true false as test reveal by with fuel never effects where` |
| Integer literals | `42`, `0xFF`, `0b1010`, `1_000_000`, `255u8` |
| String / byte literals | `"text"`, `b'a'`, escapes `\n \t \\ \" \0 \x7F \u{1F600}` |
| Operators | `+ - * / % +% -% *% == != < <= > >= && \|\| ! & \| ^ << >> ==> <==> = += -= *= /= %= &= \|= ^= <<= >>= -> => . .. ..= : , ; @ ?` |
| Wildcard | `_` alone (`_x` is an identifier) |
| Delimiters | `( ) [ ] { }` |
| Comments (trivia) | `// line`, `/// doc` (kept as `DocComment` tokens for `keel doc`) |

There are no block comments. They complicate lexing and nesting, and `//` covers every need (P3).

## 3. State machine

```mermaid
stateDiagram-v2
    [*] --> Start
    Start --> Ident: letter or _
    Start --> Number: digit
    Start --> String: quote
    Start --> Slash: /
    Start --> Op: operator char
    Start --> Newline: LF
    Start --> Start: space or tab
    Start --> [*]: EOF
    Ident --> Ident: alnum or _
    Ident --> Start: emit Ident or Keyword
    Number --> Number: digit, _, hex/bin digit
    Number --> Suffix: u or i
    Suffix --> Start: emit Int
    Number --> Start: emit Int
    String --> Escape: backslash
    Escape --> String: valid escape
    String --> Start: closing quote, emit Str
    String --> Error: newline or EOF
    Slash --> Comment: second /
    Slash --> Op: other
    Comment --> Start: LF
    Op --> Start: emit longest match
    Newline --> Start: set nl_before on next token
    Error --> Start: report L-code, resync
```

**Longest match** for operators: `<==>` beats `<=`, `==>` beats `==`, `+%` beats `+`, `..=` beats `..`.

## 4. The newline rule (also in `keel-lexical(7)`)

A newline ends a statement **unless**:

1. The previous token is a binary or assignment operator, `as`, `,`, `(`, `[`, `{`, `->`, `=>`, `:` or `.`, **or**
2. The innermost open bracket is `(` or `[` (not `{`, which holds statements), **or**
3. The next token is a clause keyword (`requires ensures decreases invariant effects where by`), `=`, `.` or `else`.

Rule 3 lists only tokens that can never start a statement, so it can never join two real statements. `{` is deliberately absent: `x` followed by a newline and `{ … }` would otherwise become a struct literal. A body brace on its own line after contracts works anyway, because a statement-ending newline also ends the expression in progress.

One implementation in `keel_lex`, used by the parser, `fmt` and the LSP:

```cpp
enum class Delim : std::uint8_t { Paren, Bracket, Brace };
bool continues_line(Kind prev, Kind next, std::optional<Delim> innermost); // the three rules
class DelimTracker { void step(Kind); std::optional<Delim> innermost() const; };
std::vector<bool> statement_breaks(std::span<const Token>); // [i]: a statement ends before token i
```

The ticket said `continues_line(prev, next, depth)`. A depth number is not enough, because `( { … } )` must count the braces, so the third argument is the innermost open delimiter. The tracker recovers from unbalanced input the same way everywhere: a closer pops back to its matching opener if there is one, and is otherwise ignored.

**Only `keel_lex` reads `Token::nl_before`.** Everything else asks `statement_breaks`, so the parser and the formatter cannot disagree about where a statement ends (law NL-002, checked by a smoke test).

## 5. Error recovery

Errors never stop the lexer. The exact rules for each code are in keel-lexical(7) DIAGNOSTICS.

- A run of characters that cannot start a token becomes **one `Error` token** and one `L0001`. That way the tokens still cover the file (LEX-001) and the parser can skip one token.
- A malformed integer literal stays one `Int` token with an `L0001` naming the rule it broke. The parser still sees a number.
- An unterminated string or byte literal (`L0002`) ends at the end of its line.
- An invalid escape (`L0003`) is kept as written.
- An out-of-range literal (`L0004`) is kept. Unsuffixed literals are never range-checked here: their digits are kept exactly and the type checker decides.

**Trivia** is everything between tokens: spaces, tabs, LF, CR before LF, `//` comments that are not doc comments, and a byte order mark at offset 0. Nothing else may be skipped.

## 6. Interface

```cpp
namespace keel::lex {
  std::vector<Token> lex(FileId, std::string_view src, Interner&, DiagSink&); // ends with Eof
  std::string_view   spelling(Kind);                 // "fn", "+=", "ident"
  std::string        decode_string(std::string_view); // token text -> bytes (valid tokens only)
  std::uint8_t       decode_byte(std::string_view);
  IntLiteral         parse_int(std::string_view);     // base, digits without '_', suffix
}
```

One pure function plus literal decoders, with no class hierarchy (P3). `lex` always returns the full token stream, even after errors. An earlier draft returned `Result<…, Unit>`, but with recovery the tokens are needed precisely when there are errors, so the parser can report more. The caller checks the `DiagSink`.

Keywords and punctuation are X-macro tables in `keel/lex.h`. `keywords_match_manual` checks the keyword table against the reserved-word list in keel-lexical(7), so the manual stays the source of truth.

`keel check --dump-tokens` (keel-check(1), KEEL-050) prints this format, then the lexer's diagnostics; the lexer goldens in `tests/regress/lex/` run it.

**The Keel port (KEEL-111).** `keelc/` has the same lexer written in Keel and proven (13-bootstrap.md section 7). `tests/tools/keel_lexdump` prints everything this lexer produces: tokens with spans and flags, comments, diagnostics with labels, notes and help, and the decoded literals. `ctest -L selfhost` checks that `keelc-lex` prints the same on every `.kl` in the repository, every fuzz seed, and 2,000 seeded random edits of them. A change to this lexer is now a change to two lexers: the diff fails until `keelc/` follows (section 5 of 13-bootstrap.md, "language changes land in C++ first").

## 7. Laws

Checked by an independent oracle (`tests/harness/lex_oracle.h`) shared by the property tests and the fuzz target:

- **LEX-001 Coverage**: tokens are in order, do not overlap, end with `Eof` at end of file, and every byte between tokens is trivia (§5).
- **LEX-002 Round-trip**: concatenating trivia and each token's text (its `Symbol`, or `spelling(kind)` for keywords and punctuation) gives back the source exactly.
- **LEX-003 Totality**: `lex` terminates on every input without crashing. Fuzzed with libFuzzer (`tests/fuzz/lex/`).
- **LEX-004 Determinism**: same input, same tokens and the same diagnostics.
- **LEX-005 Token round-trip**: any sequence of valid tokens, printed with whitespace between them, lexes back to the same kinds and texts with no diagnostics.
