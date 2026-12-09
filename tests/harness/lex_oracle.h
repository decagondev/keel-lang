// An independent checker for the lexer laws (docs/architecture/02-lexer.md §7), shared by the
// property tests and the lex fuzz target. It re-derives trivia from keel-lexical(7) without using
// any lexer code, so a bug in the lexer cannot hide in the checker too.
//   LEX-001 coverage: tokens in order, no overlap, Eof at the end, every gap byte is trivia.
//   LEX-002 round-trip: gaps + token texts (Symbol, or spelling for fixed tokens) == source.
//   No silent errors: every Error token has an L0001 diagnostic with exactly its span.
#pragma once

#include "keel/diag.h"
#include "keel/lex.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace lex_oracle {

// Trivia is space, tab, LF, CR LF, and `//` comments that are not doc comments (§5). A byte order
// mark is trivia only at offset 0. Returns the first offset in [lo, hi) that is not trivia, or hi.
inline std::size_t first_non_trivia(std::string_view src, std::size_t lo, std::size_t hi) {
    std::size_t i = lo;
    if (i == 0 && src.substr(0, std::min<std::size_t>(hi, 3)) == "\xEF\xBB\xBF") {
        i = 3;
    }
    while (i < hi) {
        const char c = src[i];
        if (c == ' ' || c == '\t' || c == '\n') {
            ++i;
        } else if (c == '\r' && i + 1 < hi && src[i + 1] == '\n') {
            i += 2;
        } else if (src.substr(i, 2) == "//") {
            const bool doc = src.substr(i, 3) == "///" && src.substr(i, 4) != "////";
            if (doc) {
                return i; // doc comments are tokens, never trivia
            }
            std::size_t end = i + 2; // a comment ends before LF, before CR LF, or at end of file
            while (end < src.size() && src[end] != '\n' &&
                   !(src[end] == '\r' && end + 1 < src.size() && src[end + 1] == '\n')) {
                ++end;
            }
            if (end > hi) {
                return i; // the comment would run into the next token
            }
            i = end;
        } else {
            return i;
        }
    }
    return hi;
}

// Empty string when every law holds; otherwise a description of the first violation.
inline std::string check(std::string_view src, const std::vector<keel::lex::Token>& tokens,
                         const keel::Interner& names, const std::vector<keel::Diagnostic>& diags) {
    using keel::lex::Kind;
    if (tokens.empty() || tokens.back().kind != Kind::Eof) {
        return "LEX-001: stream does not end with Eof";
    }
    if (tokens.back().span.lo != src.size() || tokens.back().span.hi != src.size()) {
        return "LEX-001: Eof is not at the end of the file";
    }
    std::string rebuilt;
    std::size_t cursor = 0;
    for (std::size_t k = 0; k < tokens.size(); ++k) {
        const auto& t = tokens[k];
        const std::string where = "token " + std::to_string(k) + " (" +
                                  std::string(keel::lex::spelling(t.kind)) + " at " +
                                  std::to_string(t.span.lo) + ")";
        if (t.span.lo < cursor || t.span.hi < t.span.lo || t.span.hi > src.size()) {
            return "LEX-001: " + where + " overlaps or is out of order";
        }
        if (t.kind != Kind::Eof && t.span.lo == t.span.hi) {
            return "LEX-001: " + where + " is empty";
        }
        if (const std::size_t bad = first_non_trivia(src, cursor, t.span.lo); bad != t.span.lo) {
            return "LEX-001: byte " + std::to_string(bad) + " before " + where +
                   " is neither trivia nor in a token";
        }
        rebuilt.append(src.substr(cursor, t.span.lo - cursor));
        if (keel::lex::has_text(t.kind)) {
            if (!t.text.valid()) {
                return "LEX-002: " + where + " has no text";
            }
            rebuilt.append(names.str(t.text));
        } else if (t.kind != Kind::Eof) {
            rebuilt.append(keel::lex::spelling(t.kind));
        }
        if (rebuilt.size() != t.span.hi) {
            return "LEX-002: text of " + where + " has the wrong length";
        }
        if (t.kind == Kind::Error &&
            std::none_of(diags.begin(), diags.end(), [&](const keel::Diagnostic& d) {
                return d.code == keel::Code::L0001 && d.primary == t.span;
            })) {
            return "LEX-001: " + where + " is an error token without an L0001 diagnostic";
        }
        cursor = t.span.hi;
    }
    if (rebuilt != src) {
        return "LEX-002: concatenated trivia and token texts differ from the source";
    }
    return {};
}

} // namespace lex_oracle
