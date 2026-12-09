// Laws LEX-001, 002, 004, 005 (docs/architecture/02-lexer.md §7). LEX-001/002 are checked by the
// independent oracle in tests/harness/lex_oracle.h. LEX-003 (totality) is the fuzz target
// tests/fuzz/lex/.
#include "keel/lex.h"
#include "law.h"
#include "lex_oracle.h"

#include <string>
#include <utility>
#include <vector>

namespace {

using keel::lex::Kind;

struct Run {
    keel::Interner names;
    keel::CollectingSink sink;
    std::vector<keel::lex::Token> tokens;
};

void lex_into(Run& r, const std::string& src) {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("p.kl", src);
    r.tokens = keel::lex::lex(f, src, r.names, r.sink);
}

rc::Gen<std::string> concat(rc::Gen<std::vector<std::string>> parts) {
    return rc::gen::map(std::move(parts), [](const std::vector<std::string>& ps) {
        std::string s;
        for (const auto& p : ps) {
            s += p;
        }
        return s;
    });
}

// Hostile source: fragments chosen to hit every lexer state boundary, plus arbitrary bytes.
rc::Gen<std::string> gen_hostile() {
    static const std::vector<std::string> pieces = {"fn",   "x",        "_",
                                                    "b",    "'",        "b'",
                                                    "\"",   "\\",       "\\u{",
                                                    "\\x",  "D800",     "}",
                                                    "{",    "0",        "9",
                                                    "0x",   "0b",       "_0",
                                                    "u8",   "i64",      "/",
                                                    "//",   "///",      "////",
                                                    "\n",   "\r",       "\r\n",
                                                    " ",    "\t",       "<",
                                                    "=",    "==>",      ".",
                                                    "..",   "+%",       "$",
                                                    "#",    "\xC3\xA9", "\xE2\x80\x9C",
                                                    "\xFF", "\xC3",     "\xEF\xBB\xBF",
                                                    "\x01", "\x7F"};
    return rc::gen::oneOf(
        concat(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(pieces))),
        rc::gen::arbitrary<std::string>());
}

// A valid integer literal: decimal, hex, octal or binary, an underscore between two digits when
// there are enough, and any suffix (values < 128 fit every type).
std::string digits_in_base(unsigned value, unsigned base) {
    std::string digits;
    while (true) {
        digits.insert(digits.begin(), std::string_view("0123456789abcdef")[value % base]);
        value /= base;
        if (value == 0) {
            return digits;
        }
    }
}

rc::Gen<std::pair<std::string, Kind>> gen_integer() {
    static const std::vector<std::pair<std::string, unsigned>> forms = {
        {"", 10}, {"0x", 16}, {"0o", 8}, {"0b", 2}};
    static const std::vector<std::string> suffixes = {"",   "u8",  "u16", "u32", "u64",  "usize",
                                                      "i8", "i16", "i32", "i64", "isize"};
    return rc::gen::map(rc::gen::tuple(rc::gen::elementOf(forms),
                                       rc::gen::inRange<unsigned>(0, 128),
                                       rc::gen::elementOf(suffixes)),
                        [](const auto& t) {
                            const auto& [form, value, suffix] = t;
                            std::string digits = digits_in_base(value, form.second);
                            if (digits.size() > 2) {
                                digits.insert(1, "_");
                            }
                            return std::pair{form.first + digits + suffix, Kind::Int};
                        });
}

// A valid token: (source text, kind). Literals are generated only in forms the manual allows.
rc::Gen<std::pair<std::string, Kind>> gen_token() {
    using P = std::pair<std::string, Kind>;
    const auto keyword =
        rc::gen::map(rc::gen::elementOf(std::vector<std::string_view>(keel::lex::keywords().begin(),
                                                                      keel::lex::keywords().end())),
                     [](std::string_view w) { return P{std::string(w), *keel::lex::keyword(w)}; });
    const auto ident = rc::gen::map(rc::gen::nonEmpty(rc::gen::container<std::string>(
                                        rc::gen::elementOf(std::string("abxyz_019")))),
                                    [](std::string w) {
                                        if (w[0] >= '0' && w[0] <= '9') {
                                            w.insert(0, "v");
                                        }
                                        if (w == "_" || keel::lex::keyword(w)) {
                                            w += "_";
                                        }
                                        return P{w, w == "_" ? Kind::Underscore : Kind::Ident};
                                    });
    const auto punct = rc::gen::map(
        rc::gen::inRange(0, static_cast<int>(Kind::RBrace) - static_cast<int>(Kind::Plus) + 1),
        [](int i) {
            const auto k = static_cast<Kind>(static_cast<int>(Kind::Plus) + i);
            return P{std::string(keel::lex::spelling(k)), k};
        });
    const auto integer = gen_integer();
    static const std::vector<std::string> str_pieces = {
        "a",     " ",     "\t",      "'",          "\\n",      "\\\"", "\\\\",
        "\\x41", "\\x7F", "\\u{E9}", "\\u{1F600}", "\xC3\xA9", "//"};
    const auto string =
        rc::gen::map(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(str_pieces)),
                     [](const std::vector<std::string>& ps) {
                         std::string s = "\"";
                         for (const auto& p : ps) {
                             s += p;
                         }
                         return P{s + "\"", Kind::Str};
                     });
    const auto byte = rc::gen::map(
        rc::gen::elementOf(std::vector<std::string>{"a", "\"", "\\'", "\\n", "\\xFF", "\\0", " "}),
        [](const std::string& b) { return P{"b'" + b + "'", Kind::Byte}; });
    return rc::gen::oneOf(keyword, ident, punct, integer, string, byte);
}

} // namespace

LAW("LEX-001", "tokens and trivia cover the source exactly once", [] {
    const std::string src = *gen_hostile();
    Run r;
    lex_into(r, src);
    const std::string problem = lex_oracle::check(src, r.tokens, r.names, r.sink.reported());
    RC_ASSERT(problem.substr(0, 7) != "LEX-001");
    RC_ASSERT(problem.empty() || problem.substr(0, 7) == "LEX-002");
})

LAW("LEX-002", "concatenated trivia and token texts give back the source", [] {
    const std::string src = *gen_hostile();
    Run r;
    lex_into(r, src);
    RC_ASSERT(lex_oracle::check(src, r.tokens, r.names, r.sink.reported()) == "");
})

LAW("LEX-004", "lexing is deterministic: same tokens, same diagnostics", [] {
    const std::string src = *gen_hostile();
    Run a;
    Run b;
    lex_into(a, src);
    lex_into(b, src);
    RC_ASSERT(a.tokens.size() == b.tokens.size());
    for (std::size_t i = 0; i < a.tokens.size(); ++i) {
        RC_ASSERT(a.tokens[i].kind == b.tokens[i].kind);
        RC_ASSERT(a.tokens[i].span == b.tokens[i].span);
        RC_ASSERT(a.tokens[i].nl_before == b.tokens[i].nl_before);
    }
    RC_ASSERT(a.sink.reported() == b.sink.reported());
})

LAW("LEX-005", "valid tokens printed with whitespace lex back to the same tokens, no diagnostics",
    [] {
        const auto tokens =
            *rc::gen::container<std::vector<std::pair<std::string, Kind>>>(gen_token());
        const auto seps = *rc::gen::container<std::vector<std::string>>(
            tokens.size(),
            rc::gen::elementOf(std::vector<std::string>{" ", "\t", "\n", "\r\n", " // c\n", "  "}));
        std::string src;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            src += tokens[i].first + seps[i];
        }
        Run r;
        lex_into(r, src);
        RC_ASSERT(r.sink.reported().empty());
        RC_ASSERT(r.tokens.size() == tokens.size() + 1);
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            RC_ASSERT(r.tokens[i].kind == tokens[i].second);
            RC_ASSERT(r.tokens[i].span.len() == tokens[i].first.size());
            RC_ASSERT(r.tokens[i].nl_before ==
                      (i > 0 && seps[i - 1].find('\n') != std::string::npos));
        }
    })
