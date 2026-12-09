// An independent model of the newline rule (keel-lexical(7) NEWLINES), for law NL-001. It works on
// token *spellings* copied from the manual's prose, not on keel_lex's Kind lists, so a wrong entry
// in the lexer's tables cannot hide behind the same mistake here.
#pragma once

#include "keel/lex.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace nl_oracle {

inline std::vector<bool> breaks(const std::vector<keel::lex::Token>& tokens) {
    // Rule 1: "a binary or assignment operator, `as`, `,`, `(`, `[`, `{`, `->`, `=>`, `:` or `.`"
    static const std::set<std::string_view> ends_open = {
        "+",   "-",  "*",  "/",  "%",   "+%",   "-%", "*%", "==", "!=", "<",  "<=",
        ">",   ">=", "&&", "||", "==>", "<==>", "&",  "|",  "^",  "<<", ">>", "..",
        "..=", "as", "=",  "+=", "-=",  "*=",   "/=", "%=", "&=", "|=", "^=", "<<=",
        ">>=", ",",  "(",  "[",  "{",   "->",   "=>", ":",  "."};
    // Rule 3: "a clause keyword (...), `=`, `.` or `else`"
    static const std::set<std::string_view> starts_cont = {
        "requires", "ensures", "decreases", "invariant", "effects",
        "where",    "by",      "=",         ".",         "else"};
    std::vector<bool> out(tokens.size(), false);
    std::string open; // innermost last: '(' '[' '{'
    // "Items always start fresh": a line starting with one of these closes every open bracket.
    static const std::set<std::string_view> item_keywords = {
        "fn",   "pub",   "use",  "const", "spec",  "struct", "enum",
        "type", "trait", "impl", "law",   "lemma", "extern", "test"};
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const std::string_view k = keel::lex::spelling(tokens[i].kind);
        const bool item_line = tokens[i].nl_before && item_keywords.contains(k);
        if (item_line) {
            open.clear();
        }
        if (i > 0 && tokens[i].nl_before) {
            const std::string_view prev = keel::lex::spelling(tokens[i - 1].kind);
            const bool in_parens = !open.empty() && (open.back() == '(' || open.back() == '[');
            out[i] =
                item_line || !(ends_open.contains(prev) || in_parens || starts_cont.contains(k));
        }
        if (k == "(" || k == "[" || k == "{") {
            open += k[0];
        } else if (k == ")" || k == "]" || k == "}") {
            const char want = std::string_view("([{")[std::string_view(")]}").find(k[0])];
            if (const auto at = open.rfind(want); at != std::string::npos) {
                open.erase(at);
            }
        }
    }
    return out;
}

} // namespace nl_oracle
