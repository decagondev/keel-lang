// Includes its own public header first, which proves the header is self-contained.
#include "keel/lex.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

// Hand-written single-pass lexer (docs/architecture/02-lexer.md). Every rule here is stated in
// manual/keel-lexical.7.md; when they disagree, the manual wins and this file has a bug.

namespace keel::lex {
namespace {

// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define KEEL_LEX_SPELL(name, text) std::string_view{text},
constexpr std::array kSpellings{KEEL_LEX_KEYWORDS(KEEL_LEX_SPELL) KEEL_LEX_PUNCT(KEEL_LEX_SPELL)
                                    KEEL_LEX_TEXT(KEEL_LEX_SPELL)};
constexpr std::array kKeywordSpellings{KEEL_LEX_KEYWORDS(KEEL_LEX_SPELL)};
#undef KEEL_LEX_SPELL
#define KEEL_LEX_PAIR(name, text) std::pair{Kind::name, std::string_view{text}},
constexpr std::array kKeywordTable{KEEL_LEX_KEYWORDS(KEEL_LEX_PAIR)};
constexpr std::array kPunctTable{KEEL_LEX_PUNCT(KEEL_LEX_PAIR)};
#undef KEEL_LEX_PAIR
// NOLINTEND(cppcoreguidelines-macro-usage)

constexpr std::array<std::string_view, 10> kSuffixes{"u8", "u16", "u32", "u64", "usize",
                                                     "i8", "i16", "i32", "i64", "isize"};
constexpr std::array<unsigned, 10> kSuffixBits{8, 16, 32, 64, 64, 8, 16, 32, 64, 64};
constexpr std::size_t kFirstSigned = 5;
constexpr std::size_t kMaxPunct = 4; // "<==>"

bool is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool is_digit(char c) {
    return c >= '0' && c <= '9';
}
bool is_alnum(char c) {
    return is_alpha(c) || is_digit(c);
}
int hex_value(char c) {
    if (is_digit(c)) {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}
bool is_punct_start(char c) {
    return std::string_view("+-*/%=!<>&|^.:,;@?()[]{}").find(c) != std::string_view::npos;
}

constexpr std::string_view kHexDigits = "0123456789ABCDEF";
std::string hex_byte(unsigned char b) {
    return {kHexDigits[b >> 4U], kHexDigits[b & 0xFU]};
}

// 16, 8 or 2 for the integer prefix letters x, o, b; 0 for anything else.
unsigned prefix_base(char p) {
    if (p == 'x') {
        return 16;
    }
    if (p == 'o') {
        return 8;
    }
    return p == 'b' ? 2 : 0;
}

// Largest magnitude a suffixed literal may have: 2^bits - 1 unsigned, 2^(bits-1) signed, so that
// `-128i8` lexes (keel-lexical(7) INTEGER LITERALS).
std::uint64_t max_magnitude(unsigned bits, bool is_signed) {
    if (is_signed) {
        return std::uint64_t{1} << (bits - 1);
    }
    return bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1;
}
std::string code_point_name(std::uint32_t cp) {
    const std::string out = "U+";
    std::string digits;
    for (; cp != 0; cp >>= 4U) {
        digits.insert(digits.begin(), kHexDigits[cp & 0xFU]);
    }
    while (digits.size() < 4) {
        digits.insert(digits.begin(), '0');
    }
    return out + digits;
}

// Strict UTF-8 (RFC 3629): no overlongs, no surrogates, nothing above U+10FFFF.
struct Utf8 {
    std::uint32_t cp = 0;
    std::uint32_t len = 1;
    bool ok = false;
};
Utf8 decode_utf8(std::string_view s, std::size_t at) {
    const auto b0 = static_cast<unsigned char>(s[at]);
    if (b0 < 0x80U) {
        return {b0, 1, true};
    }
    std::uint32_t len = 0;
    std::uint32_t cp = 0;
    std::uint32_t min = 0;
    if ((b0 & 0xE0U) == 0xC0U) {
        len = 2, cp = b0 & 0x1FU, min = 0x80;
    } else if ((b0 & 0xF0U) == 0xE0U) {
        len = 3, cp = b0 & 0x0FU, min = 0x800;
    } else if ((b0 & 0xF8U) == 0xF0U) {
        len = 4, cp = b0 & 0x07U, min = 0x10000;
    } else {
        return {};
    }
    if (at + len > s.size()) {
        return {};
    }
    for (std::uint32_t k = 1; k < len; ++k) {
        const auto b = static_cast<unsigned char>(s[at + k]);
        if ((b & 0xC0U) != 0x80U) {
            return {};
        }
        cp = (cp << 6U) | (b & 0x3FU);
    }
    if (cp < min || cp > 0x10FFFFU || (cp >= 0xD800U && cp <= 0xDFFFU)) {
        return {};
    }
    return {cp, len, true};
}
void encode_utf8(std::uint32_t cp, std::string& out) {
    if (cp < 0x80U) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800U) {
        out += static_cast<char>(0xC0U | (cp >> 6U));
        out += static_cast<char>(0x80U | (cp & 0x3FU));
    } else if (cp < 0x10000U) {
        out += static_cast<char>(0xE0U | (cp >> 12U));
        out += static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU));
        out += static_cast<char>(0x80U | (cp & 0x3FU));
    } else {
        out += static_cast<char>(0xF0U | (cp >> 18U));
        out += static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU));
        out += static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU));
        out += static_cast<char>(0x80U | (cp & 0x3FU));
    }
}

// True for a character the source may never contain raw: C0 controls except tab and LF, and DEL.
// (CR is allowed only directly before LF; callers check that case first.)
bool is_forbidden_control(std::uint32_t cp) {
    return (cp < 0x20U && cp != '\t' && cp != '\n') || cp == 0x7FU;
}

// One escape sequence starting at the backslash `s[at]`. Shared by the lexer (validation) and the
// decoders, so the two cannot disagree. `len` never runs past the end of the line.
struct Escape {
    std::uint32_t len = 0;
    std::uint32_t value = 0;
    bool unicode = false;   // \u{...}: value is a code point, not a byte
    std::string_view error; // empty when valid
};

bool ends_line(std::string_view s, std::size_t i) {
    return i >= s.size() || s[i] == '\n' || s[i] == '\r';
}

Escape parse_hex_escape(std::string_view s, std::size_t at, bool byte_literal) {
    std::uint32_t len = 2;
    std::uint32_t value = 0;
    while (len < 4 && !ends_line(s, at + len) && hex_value(s[at + len]) >= 0) {
        value = value * 16 + static_cast<std::uint32_t>(hex_value(s[at + len]));
        ++len;
    }
    if (len < 4) {
        return {len, 0, false, R"(`\x` needs exactly two hex digits, like `\x7F`)"};
    }
    if (!byte_literal && value > 0x7FU) {
        return {len, value, false,
                R"(`\x` above `\x7F` in a string would not be UTF-8; use `\u{...}`)"};
    }
    return {len, value, false, {}};
}

Escape parse_unicode_escape(std::string_view s, std::size_t at, bool byte_literal) {
    constexpr std::string_view kShape =
        R"(`\u` needs `{`, 1 to 6 hex digits and `}`, like `\u{E9}`)";
    std::uint32_t len = 2;
    if (ends_line(s, at + len) || s[at + len] != '{') {
        return {len, 0, true, kShape};
    }
    ++len;
    std::uint32_t value = 0;
    std::uint32_t digits = 0;
    while (!ends_line(s, at + len) && hex_value(s[at + len]) >= 0) { // span covers every digit
        if (digits < 7) {
            value = value * 16 + static_cast<std::uint32_t>(hex_value(s[at + len]));
        }
        ++len, ++digits;
    }
    const bool closed = !ends_line(s, at + len) && s[at + len] == '}';
    len += closed ? 1 : 0;
    if (digits == 0 || digits > 6 || !closed) {
        return {len, 0, true, kShape};
    }
    if (byte_literal) { // checked after the shape, so the error underlines the whole escape
        return {len, 0, true, R"(`\u{...}` is not allowed in a byte literal; use `\xHH`)"};
    }
    if (value > 0x10FFFFU || (value >= 0xD800U && value <= 0xDFFFU)) {
        return {len, value, true, "not a Unicode scalar value (surrogate or above U+10FFFF)"};
    }
    return {len, value, true, {}};
}

Escape parse_escape(std::string_view s, std::size_t at, bool byte_literal) {
    if (ends_line(s, at + 1)) {
        return {1, 0, false, R"(`\` at the end of the line)"};
    }
    switch (s[at + 1]) {
    case 'n':
        return {2, '\n', false, {}};
    case 'r':
        return {2, '\r', false, {}};
    case 't':
        return {2, '\t', false, {}};
    case '0':
        return {2, 0, false, {}};
    case '\\':
        return {2, '\\', false, {}};
    case '"':
        return {2, '"', false, {}};
    case '\'':
        return {2, '\'', false, {}};
    case 'x':
        return parse_hex_escape(s, at, byte_literal);
    case 'u':
        return parse_unicode_escape(s, at, byte_literal);
    default: {
        const Utf8 c = decode_utf8(s, at + 1);
        return {1 + (c.ok ? c.len : 1), 0, false, "unknown escape"};
    }
    }
}

// What to say about a character that cannot start a token.
struct Complaint {
    std::string message;
    std::string help;
};
Complaint complain(std::string_view s, std::size_t at) {
    const Utf8 c = decode_utf8(s, at);
    if (!c.ok) {
        return {"invalid UTF-8 byte 0x" + hex_byte(static_cast<unsigned char>(s[at])),
                "Keel source files are UTF-8"};
    }
    if (c.cp == '\r') {
        return {"lone carriage return", "line endings are LF or CR LF"};
    }
    if (is_forbidden_control(c.cp) || (c.cp >= 0x80U && c.cp < 0xA0U)) {
        return {"unexpected control character " + code_point_name(c.cp), "remove it"};
    }
    const std::string shown = std::string(s.substr(at, c.len));
    switch (c.cp) {
    case '\'':
        return {"unexpected character `'`", "byte literals are written `b'a'`; strings use `\"`"};
    case '#':
        return {"unexpected character `#`", "comments start with `//`"};
    case 0x00A0U:
        return {"non-breaking space (U+00A0)", "use an ordinary space"};
    case 0x200BU:
    case 0xFEFFU:
        return {"invisible character " + code_point_name(c.cp), "remove it"};
    case 0x2018U:
    case 0x2019U:
        return {"curly quote `" + shown + "`", "byte literals use straight quotes: `b'a'`"};
    case 0x201CU:
    case 0x201DU:
        return {"curly quote `" + shown + "`", "strings use straight quotes: `\"`"};
    case 0x2212U:
        return {"unicode minus sign `" + shown + "`", "use `-`"};
    default:
        break;
    }
    if (c.cp >= 0x80U) {
        return {"unexpected character `" + shown + "` (" + code_point_name(c.cp) + ")",
                "identifiers are ASCII; non-ASCII text belongs in strings and comments"};
    }
    return {"unexpected character `" + shown + "`", {}};
}

class Lexer {
  public:
    Lexer(FileId file, std::string_view src, Interner& names, DiagSink& diags)
        : file_(file), src_(src), names_(names), diags_(diags) {}

    // Also collect the `//` comments (not `///`) into `comments` (keel-fmt(1), KEEL-100).
    void keep_comments(std::vector<Comment>* comments) { comments_ = comments; }

    std::vector<Token> run() {
        if (src_.starts_with("\xEF\xBB\xBF")) {
            pos_ = text_start_ = 3; // byte order mark: trivia
        }
        while (pos_ < src_.size()) {
            step();
        }
        emit(Kind::Eof, pos_);
        return std::move(out_);
    }

  private:
    [[nodiscard]] char at(std::size_t i) const { return i < src_.size() ? src_[i] : '\0'; }
    [[nodiscard]] Span span(std::size_t lo, std::size_t hi) const {
        return {file_, static_cast<std::uint32_t>(lo), static_cast<std::uint32_t>(hi)};
    }
    [[nodiscard]] bool line_ends_at(std::size_t i) const {
        return i >= src_.size() || src_[i] == '\n' || (src_[i] == '\r' && at(i + 1) == '\n');
    }

    void report(Code code, std::size_t lo, std::size_t hi, std::string message,
                std::string help = {}) {
        Diagnostic d(code, span(lo, hi), std::move(message));
        if (!help.empty()) {
            d.with_help(std::move(help));
        }
        diags_.report(std::move(d));
    }

    // Emits a token from pos_ to `end` and moves past it.
    void emit(Kind kind, std::size_t end) {
        const bool first_column = pos_ == text_start_ || src_[pos_ - 1] == '\n';
        Token t{kind, span(pos_, end), {}, nl_, first_column};
        if (has_text(kind)) {
            t.text = names_.intern(src_.substr(pos_, end - pos_));
        }
        out_.push_back(t);
        nl_ = false;
        pos_ = end;
    }

    void step() {
        const char c = src_[pos_];
        if (c == ' ' || c == '\t') {
            ++pos_;
        } else if (c == '\n') {
            nl_ = true, ++pos_;
        } else if (c == '\r' && at(pos_ + 1) == '\n') {
            nl_ = true, pos_ += 2;
        } else if (c == '/' && at(pos_ + 1) == '/') {
            comment();
        } else if (c == 'b' && at(pos_ + 1) == '\'') {
            byte_literal();
        } else if (is_alpha(c)) {
            word();
        } else if (is_digit(c)) {
            number();
        } else if (c == '"') {
            string_literal();
        } else if (is_punct_start(c)) {
            punct();
        } else {
            error_run();
        }
    }

    // Can a token or trivia start at i? Error runs stop there.
    [[nodiscard]] bool can_start(std::size_t i) const {
        const char c = src_[i];
        return c == ' ' || c == '\t' || c == '\n' || (c == '\r' && at(i + 1) == '\n') ||
               is_alnum(c) || c == '"' || is_punct_start(c);
    }

    // Characters inside comments and literals: report the forbidden ones and keep going.
    // Returns the length of the character at i.
    std::uint32_t check_char(std::size_t i) {
        const Utf8 c = decode_utf8(src_, i);
        if (!c.ok || is_forbidden_control(c.cp) || c.cp == '\r') {
            const Complaint what = complain(src_, i);
            report(Code::L0001, i, i + c.len, what.message, what.help);
        }
        return c.len;
    }

    void comment() {
        std::size_t end = pos_ + 2;
        while (!line_ends_at(end)) {
            end += check_char(end);
        }
        const bool doc = at(pos_ + 2) == '/' && at(pos_ + 3) != '/';
        if (doc) {
            emit(Kind::Doc, end);
            return;
        }
        if (comments_ != nullptr) {
            std::size_t before = pos_; // nothing but blanks before it on its line?
            while (before > 0 && (src_[before - 1] == ' ' || src_[before - 1] == '\t')) {
                --before;
            }
            comments_->push_back({span(pos_, end), before == 0 || src_[before - 1] == '\n'});
        }
        pos_ = end; // trivia
    }

    void word() {
        std::size_t end = pos_;
        while (end < src_.size() && is_alnum(src_[end])) {
            ++end;
        }
        const std::string_view w = src_.substr(pos_, end - pos_);
        if (w == "_") {
            emit(Kind::Underscore, end);
        } else if (const auto kw = keyword(w)) {
            emit(*kw, end);
        } else {
            emit(Kind::Ident, end);
        }
    }

    void punct() {
        for (std::size_t len = std::min(kMaxPunct, src_.size() - pos_); len > 0; --len) {
            const std::string_view candidate =
                src_.substr(pos_, len); // exactly len bytes (BUG-0013)
            for (const auto& [kind, text] : kPunctTable) {
                if (candidate == text) {
                    emit(kind, pos_ + len);
                    return;
                }
            }
        }
        KEEL_UNREACHABLE("is_punct_start accepted a character no punctuation starts with");
    }

    void error_run() {
        const std::size_t start = pos_;
        const Complaint first = complain(src_, start);
        std::size_t end = start;
        std::size_t count = 0;
        const auto take_one = [&] {
            const Utf8 c = decode_utf8(src_, end);
            end += c.ok ? c.len : 1;
            ++count;
        };
        take_one(); // the character that brought us here, whatever follows
        while (end < src_.size() && !can_start(end)) {
            take_one();
        }
        Diagnostic d(Code::L0001, span(start, end), first.message);
        if (count > 1) {
            d.with_note("followed by " + std::to_string(count - 1) + " more character" +
                        (count > 2 ? "s" : "") + " that cannot start a token");
        }
        if (!first.help.empty()) {
            d.with_help(first.help);
        }
        diags_.report(std::move(d));
        emit(Kind::Error, end);
    }

    // Integer literal: the whole alphanumeric run is one token; the first broken rule is reported.
    void number() {
        std::size_t end = pos_;
        while (end < src_.size() && is_alnum(src_[end])) {
            ++end;
        }
        const std::size_t start = pos_;
        const bool well_formed = number_rules_hold(end);
        emit(Kind::Int, end);
        if (well_formed) {
            range_check(src_.substr(start, end - start), start);
        }
    }

    // The prefix (`0x`, `0o`, `0b`): sets base and the index of the first digit. False on error.
    bool number_prefix(std::string_view run, unsigned& base, std::size_t& first) {
        base = 10, first = 0;
        if (run.size() < 2 || run[0] != '0') {
            return true;
        }
        const char p = run[1];
        if (p == 'X' || p == 'O' || p == 'B') {
            report(Code::L0001, pos_ + 1, pos_ + 2, "integer prefixes are lowercase",
                   std::string("write `0") + static_cast<char>(p - 'A' + 'a') + "`");
            return false;
        }
        if (prefix_base(p) != 0) {
            base = prefix_base(p), first = 2;
        }
        return true;
    }

    // Digits in run[first, last): underscores between digits, every digit valid for the base.
    bool number_digits(std::string_view run, unsigned base, std::size_t first, std::size_t last) {
        if (first == last) {
            report(Code::L0001, pos_, pos_ + 2,
                   "expected digits after `" + std::string(run.substr(0, 2)) + "`");
            return false;
        }
        for (std::size_t k = first; k < last; ++k) {
            if (run[k] == '_' && (k == first || k + 1 == last || run[k + 1] == '_')) {
                report(Code::L0001, pos_ + k, pos_ + k + 1, "`_` must be between two digits");
                return false;
            }
            if (run[k] != '_' && hex_value(run[k]) >= static_cast<int>(base)) {
                const std::string_view digit_kind = base == 2 ? "a binary" : "an octal";
                report(Code::L0001, pos_ + k, pos_ + k + 1,
                       "`" + std::string(1, run[k]) + "` is not " + std::string(digit_kind) +
                           " digit");
                return false;
            }
        }
        if (base == 10 && run[0] == '0' && last > 1) {
            report(Code::L0001, pos_, pos_ + last, "integer literal with a leading zero",
                   "write it without the zero, or use `0o` for octal");
            return false;
        }
        return true;
    }

    bool number_rules_hold(std::size_t end) {
        const std::string_view run = src_.substr(pos_, end - pos_);
        unsigned base = 10;
        std::size_t first = 0;
        if (!number_prefix(run, base, first)) {
            return false;
        }
        const auto is_body = [&](char c) {
            return c == '_' || (base == 16 ? hex_value(c) >= 0 : is_digit(c));
        };
        std::size_t last = first;
        while (last < run.size() && is_body(run[last])) {
            ++last;
        }
        if (!number_digits(run, base, first, last)) {
            return false;
        }
        const std::string_view suffix = run.substr(last);
        if (!suffix.empty() &&
            std::find(kSuffixes.begin(), kSuffixes.end(), suffix) == kSuffixes.end()) {
            report(Code::L0001, pos_ + last, end,
                   "unknown integer suffix `" + std::string(suffix) + "`",
                   "suffixes are u8 u16 u32 u64 usize i8 i16 i32 i64 isize");
            return false;
        }
        return true;
    }

    void range_check(std::string_view text, std::size_t lo) {
        const IntLiteral lit = parse_int(text);
        if (!lit.suffix) {
            return; // unsuffixed: any size here; the type checker decides
        }
        const auto index = static_cast<std::size_t>(*lit.suffix);
        const unsigned bits = kSuffixBits.at(index);
        const bool is_signed = index >= kFirstSigned;
        const std::uint64_t limit = max_magnitude(bits, is_signed);
        std::uint64_t value = 0;
        bool too_big = false;
        for (const char c : lit.digits) {
            const auto d = static_cast<std::uint64_t>(hex_value(c));
            if (value > (~std::uint64_t{0} - d) / lit.base) {
                too_big = true;
                break;
            }
            value = value * lit.base + d;
        }
        if (too_big || value > limit) {
            const std::string type(kSuffixes.at(index));
            const std::string range =
                is_signed ? "-" + std::to_string(limit) + "..=" + std::to_string(limit - 1)
                          : "0..=" + std::to_string(limit);
            report(Code::L0004, lo, lo + text.size(),
                   "`" + std::string(text) + "` does not fit `" + type + "`",
                   "`" + type + "` holds " + range);
        }
    }

    // Walks literal content up to `close` or the end of the line. Returns where it stopped.
    std::size_t literal_body(std::size_t i, char close, bool byte_mode, bool& bad) {
        while (!line_ends_at(i) && src_[i] != close) {
            if (src_[i] == '\\') {
                const Escape e = parse_escape(src_, i, byte_mode);
                if (e.len == 1) { // `\` at the end of the line: the literal is unterminated (L0002)
                    ++i;
                    bad = true;
                    break;
                }
                if (!e.error.empty()) {
                    report(Code::L0003, i, i + e.len, "invalid escape: " + std::string(e.error));
                    bad = true;
                }
                i += e.len;
            } else {
                const std::size_t before = diags_.error_count();
                i += check_char(i);
                bad = bad || diags_.error_count() != before;
            }
        }
        return i;
    }

    void unterminated(std::size_t end, std::string_view what) {
        Diagnostic d(Code::L0002, span(pos_, end), "unterminated " + std::string(what));
        d.with_label(span(pos_, pos_ + 1), "starts here")
            .with_help("close it on the same line; use `\\n` for a line break");
        diags_.report(std::move(d));
        emit(what == "string" ? Kind::Str : Kind::Byte, end);
    }

    void string_literal() {
        bool bad = false;
        const std::size_t i = literal_body(pos_ + 1, '"', false, bad);
        if (line_ends_at(i)) {
            unterminated(i, "string");
        } else {
            emit(Kind::Str, i + 1);
        }
    }

    void byte_literal() {
        const std::size_t open = pos_ + 2;
        if (line_ends_at(open)) {
            unterminated(open, "byte literal");
            return;
        }
        if (src_[open] == '\'') {
            report(Code::L0004, pos_, open + 1, "empty byte literal",
                   "a byte literal holds exactly one byte, like `b'a'`");
            emit(Kind::Byte, open + 1);
            return;
        }
        bool bad = false;
        std::size_t i = open;
        if (src_[open] == '\\') {
            const Escape e = parse_escape(src_, open, true);
            if (!e.error.empty() && e.len > 1) {
                report(Code::L0003, open, open + e.len, "invalid escape: " + std::string(e.error));
                bad = true;
            }
            i += e.len;
        } else {
            const Utf8 c = decode_utf8(src_, open);
            const std::size_t before = diags_.error_count();
            i += check_char(open);
            bad = diags_.error_count() != before;
            if (!bad && c.cp >= 0x80U) {
                report(Code::L0004, open, i,
                       "`" + std::string(src_.substr(open, c.len)) + "` is " +
                           std::to_string(c.len) + " bytes; a byte literal holds one",
                       "write the byte as `\\xHH`, or use a string");
                bad = true;
            }
        }
        if (!line_ends_at(i) && src_[i] == '\'') {
            emit(Kind::Byte, i + 1);
            return;
        }
        const std::size_t close = literal_body(i, '\'', true, bad);
        if (line_ends_at(close)) {
            unterminated(close, "byte literal");
            return;
        }
        if (!bad) {
            report(Code::L0004, pos_, close + 1, "a byte literal holds exactly one byte",
                   "use a string for more than one character");
        }
        emit(Kind::Byte, close + 1);
    }

    FileId file_;
    std::string_view src_;
    // A Lexer lives for one call to lex(); it borrows the caller's interner and sink.
    Interner& names_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    DiagSink& diags_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    std::size_t pos_ = 0;
    bool nl_ = false;
    std::size_t text_start_ = 0; // after any byte order mark
    std::vector<Token> out_;
    std::vector<Comment>* comments_ = nullptr; // keep_comments
};

} // namespace

std::vector<Token> lex(FileId file, std::string_view src, Interner& names, DiagSink& diags) {
    KEEL_ASSERT(src.size() < UINT32_MAX, "file too large for Span");
    names.intern("spec"); // a module name in `use std.spec.{...}` (the parser cannot intern)
    return Lexer(file, src, names, diags).run();
}

std::vector<Comment> comments(FileId file, std::string_view src) {
    KEEL_ASSERT(src.size() < UINT32_MAX, "file too large for Span");
    Interner names;
    CollectingSink sink; // the same text lexed for tokens reports its own errors
    std::vector<Comment> out;
    Lexer lexer(file, src, names, sink);
    lexer.keep_comments(&out);
    (void)lexer.run();
    return out;
}

std::string_view spelling(Kind kind) {
    return kSpellings.at(static_cast<std::size_t>(kind));
}

std::optional<Kind> keyword(std::string_view word) {
    for (const auto& [kind, text] : kKeywordTable) {
        if (text == word) {
            return kind;
        }
    }
    return std::nullopt;
}

std::span<const std::string_view> keywords() {
    return kKeywordSpellings;
}

bool has_text(Kind kind) {
    return kind == Kind::Ident || kind == Kind::Int || kind == Kind::Str || kind == Kind::Byte ||
           kind == Kind::Doc || kind == Kind::Error;
}

bool literal_closed(Kind kind, std::string_view text) {
    if (kind != Kind::Str && kind != Kind::Byte) {
        return true;
    }
    const char quote = kind == Kind::Str ? '"' : '\'';
    const std::size_t open = kind == Kind::Str ? 1 : 2; // `"` or `b'`
    if (text.size() <= open || text.back() != quote) {
        return false;
    }
    // The last quote closes the literal unless an odd number of backslashes escapes it.
    std::size_t slashes = 0;
    for (std::size_t i = text.size() - 1; i > open && text[i - 1] == '\\'; --i) {
        ++slashes;
    }
    return slashes % 2 == 0;
}

std::string decode_string(std::string_view text) {
    KEEL_ASSERT(text.size() >= 2 && text.front() == '"' && text.back() == '"',
                "not a string token");
    std::string out;
    for (std::size_t i = 1; i + 1 < text.size();) {
        if (text[i] != '\\') {
            out += text[i++];
            continue;
        }
        const Escape e = parse_escape(text, i, false);
        KEEL_ASSERT(e.error.empty(), "decode_string on a string that did not lex cleanly");
        if (e.unicode) {
            encode_utf8(e.value, out);
        } else {
            out += static_cast<char>(e.value);
        }
        i += e.len;
    }
    return out;
}

std::uint8_t decode_byte(std::string_view text) {
    KEEL_ASSERT(text.size() >= 4 && text.starts_with("b'") && text.back() == '\'',
                "not a byte token");
    if (text[2] != '\\') {
        return static_cast<std::uint8_t>(text[2]);
    }
    const Escape e = parse_escape(text, 2, true);
    KEEL_ASSERT(e.error.empty(), "decode_byte on a byte literal that did not lex cleanly");
    return static_cast<std::uint8_t>(e.value);
}

IntLiteral parse_int(std::string_view text) {
    IntLiteral lit;
    std::size_t i = 0;
    if (text.size() >= 2 && text[0] == '0' && prefix_base(text[1]) != 0) {
        lit.base = prefix_base(text[1]);
        i = 2;
    }
    for (; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '_') {
            continue;
        }
        if (lit.base == 16 ? hex_value(c) < 0 : !is_digit(c)) {
            break;
        }
        lit.digits += c;
    }
    const std::string_view suffix = text.substr(i);
    for (std::size_t k = 0; k < kSuffixes.size(); ++k) {
        if (suffix == kSuffixes.at(k)) {
            lit.suffix = static_cast<IntSuffix>(k);
        }
    }
    return lit;
}

namespace {

std::optional<Delim> opener(Kind kind) {
    if (kind == Kind::LParen) {
        return Delim::Paren;
    }
    if (kind == Kind::LBracket) {
        return Delim::Bracket;
    }
    return kind == Kind::LBrace ? std::optional{Delim::Brace} : std::nullopt;
}

std::optional<Delim> closer(Kind kind) {
    if (kind == Kind::RParen) {
        return Delim::Paren;
    }
    if (kind == Kind::RBracket) {
        return Delim::Bracket;
    }
    return kind == Kind::RBrace ? std::optional{Delim::Brace} : std::nullopt;
}

bool is_one_of(Kind kind, std::initializer_list<Kind> kinds) {
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

// Rule 1: a line ending with one of these cannot be a complete statement.
bool leaves_line_open(Kind last) {
    return is_one_of(
        last, {Kind::Plus,     Kind::Minus,     Kind::Star,     Kind::Slash,   Kind::Percent,
               Kind::PlusWrap, Kind::MinusWrap, Kind::StarWrap, Kind::EqEq,    Kind::NotEq,
               Kind::Lt,       Kind::LtEq,      Kind::Gt,       Kind::GtEq,    Kind::AndAnd,
               Kind::OrOr,     Kind::Implies,   Kind::Iff,      Kind::Amp,     Kind::Pipe,
               Kind::Caret,    Kind::Shl,       Kind::Shr,      Kind::DotDot,  Kind::DotDotEq,
               Kind::KwAs,     Kind::Eq,        Kind::PlusEq,   Kind::MinusEq, Kind::StarEq,
               Kind::SlashEq,  Kind::PercentEq, Kind::AmpEq,    Kind::PipeEq,  Kind::CaretEq,
               Kind::ShlEq,    Kind::ShrEq,     Kind::Comma,    Kind::LParen,  Kind::LBracket,
               Kind::LBrace,   Kind::Arrow,     Kind::FatArrow, Kind::Colon,   Kind::Dot});
}

// Rule 3: a line starting with one of these continues the previous one. None can start a statement.
bool continues_previous(Kind first) {
    return is_one_of(first, {Kind::KwRequires, Kind::KwEnsures, Kind::KwDecreases,
                             Kind::KwInvariant, Kind::KwEffects, Kind::KwWhere, Kind::KwBy,
                             Kind::Eq, Kind::Dot, Kind::KwElse});
}

} // namespace

bool is_item_keyword(Kind kind) {
    return is_one_of(kind, {Kind::KwFn, Kind::KwPub, Kind::KwUse, Kind::KwConst, Kind::KwSpec,
                            Kind::KwStruct, Kind::KwEnum, Kind::KwType, Kind::KwTrait, Kind::KwImpl,
                            Kind::KwLaw, Kind::KwLemma, Kind::KwExtern, Kind::KwTest});
}

bool begins_line(const Token& token) {
    return token.nl_before;
}

bool in_first_column(const Token& token) {
    return token.first_column;
}

bool continues_line(Kind prev, Kind next, std::optional<Delim> innermost) {
    const bool inside_parens = innermost == Delim::Paren || innermost == Delim::Bracket; // rule 2
    return leaves_line_open(prev) || inside_parens || continues_previous(next);
}

void DelimTracker::step(Kind kind) {
    if (const auto open = opener(kind)) {
        open_.push_back(*open);
    } else if (const auto close = closer(kind)) {
        const auto match = std::find(open_.rbegin(), open_.rend(), *close);
        if (match != open_.rend()) {
            open_.erase(std::prev(match.base()), open_.end()); // pop back to the matching opener
        }
    }
}

std::optional<Delim> DelimTracker::innermost() const {
    return open_.empty() ? std::nullopt : std::optional{open_.back()};
}

std::vector<bool> statement_breaks(std::span<const Token> tokens) {
    std::vector<bool> breaks(tokens.size(), false);
    DelimTracker delims;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const bool item_line = starts_item_line(tokens[i]);
        if (item_line) {
            delims = DelimTracker{}; // items always start fresh
        }
        if (i > 0 && tokens[i].nl_before) {
            // ... even after an operator: `x: Option<u8>` ends with `>`, then `fn` starts an item.
            breaks[i] = item_line ||
                        !continues_line(tokens[i - 1].kind, tokens[i].kind, delims.innermost());
        }
        delims.step(tokens[i].kind);
    }
    return breaks;
}

std::string dump(const Token& token, bool statement_break, const SourceMap& sources,
                 const Interner& names) {
    const LineCol at = sources.line_col(token.span.file, token.span.lo);
    std::string out = std::to_string(at.line) + ":" + std::to_string(at.col) + " ";
    if (token.nl_before) {
        out += statement_break ? "end " : "nl ";
    }
    out += spelling(token.kind);
    if (token.text.valid()) {
        out += ' ';
        const std::string_view text = names.str(token.text);
        for (std::size_t i = 0; i < text.size();) {
            const Utf8 c = decode_utf8(text, i);
            if (!c.ok || c.cp < 0x20U || c.cp == 0x7FU || (c.cp >= 0x80U && c.cp < 0xA0U)) {
                out += "\\x" + hex_byte(static_cast<unsigned char>(text[i]));
                ++i; // a byte at a time, so invalid sequences show every byte
            } else {
                out.append(text.substr(i, c.len));
                i += c.len;
            }
        }
    }
    return out;
}

} // namespace keel::lex
