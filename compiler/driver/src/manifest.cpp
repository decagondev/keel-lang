// keel.toml (keel.toml(5) SYNTAX and KEYS). Two steps: the TOML subset into tables of keys, each
// with its place, then the keys keel defines, checked one by one. Every mistake is reported where
// it starts; a line that does not parse is skipped, so one run shows every mistake it can.
#include "manifest.h"

#include "keel/resolve.h"
#include "keel/smt.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace keel::driver {
namespace {

struct Value;

struct Entry {
    std::string key;
    Span key_span;
    std::vector<Value> value; // exactly one: a vector, since Value is incomplete here
};

struct Value {
    enum class Kind : std::uint8_t { String, Integer, Bool, Table };
    Kind kind = Kind::String;
    std::string text; // String
    std::int64_t integer = 0;
    bool boolean = false;
    std::vector<Entry> table; // Table (inline)
    Span span;
};

struct Table {
    std::string name;
    Span span; // the `[name]` header
    std::vector<Entry> entries;
};

bool key_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}
bool digit(char c) {
    return c >= '0' && c <= '9';
}

std::string kind_name(Value::Kind k) {
    switch (k) {
    case Value::Kind::String:
        return "a string";
    case Value::Kind::Integer:
        return "an integer";
    case Value::Kind::Bool:
        return "a boolean";
    case Value::Kind::Table:
        return "an inline table";
    }
    return "a value";
}

std::string closest_hint(std::string_view word, std::span<const std::string_view> candidates) {
    // A key cut short (`timeout` for `timeout_ms`) names the one key it begins.
    std::vector<std::string_view> longer;
    for (const std::string_view c : candidates) {
        if (word.size() >= 3 && c.size() > word.size() && c.starts_with(word)) {
            longer.push_back(c);
        }
    }
    if (longer.size() == 1) {
        return "did you mean `" + std::string(longer[0]) + "`?";
    }
    // Else the rule of names in code (keel-modules(7)): one edit for up to four characters, two
    // for longer words, and nothing on a tie.
    const std::size_t limit = word.size() <= 4 ? 1 : 2;
    std::size_t best = limit + 1;
    std::vector<std::string_view> at_best;
    for (const std::string_view c : candidates) {
        const std::size_t d = resolve::edit_distance(word, c);
        if (d > limit || d > best) {
            continue;
        }
        if (d < best) {
            best = d;
            at_best.clear();
        }
        at_best.push_back(c);
    }
    return at_best.size() == 1 ? "did you mean `" + std::string(at_best[0]) + "`?" : "";
}

// ---- Step 1: the TOML subset

class Reader {
  public:
    Reader(std::string_view text, FileId file, DiagSink& sink)
        : text_(text), file_(file), sink_(&sink) {}

    std::vector<Table> read() {
        std::size_t start = 0;
        while (start <= text_.size()) {
            std::size_t end = text_.find('\n', start);
            if (end == std::string_view::npos) {
                end = text_.size();
            }
            line(start, end);
            start = end + 1;
        }
        return std::move(tables_);
    }

  private:
    std::string_view text_;
    FileId file_;
    DiagSink* sink_;
    std::vector<Table> tables_;
    bool in_table_ = false;
    std::size_t pos_ = 0;
    std::size_t end_ = 0;

    [[nodiscard]] Span span(std::size_t lo, std::size_t hi) const {
        return Span{file_, static_cast<std::uint32_t>(lo), static_cast<std::uint32_t>(hi)};
    }
    // Reports at [lo, hi) and returns false, for `return error(...)`.
    bool error(std::size_t lo, std::size_t hi, std::string message, std::string help = "") {
        // Within the line: a place past its end (an `=` with nothing after it) is its end.
        lo = std::min(lo, end_);
        hi = std::min(std::max(hi, lo), end_);
        Diagnostic d(Code::D0001, span(lo, hi), std::move(message));
        if (!help.empty()) {
            d.with_help(std::move(help));
        }
        sink_->report(std::move(d));
        return false;
    }

    [[nodiscard]] char peek(std::size_t ahead = 0) const {
        return pos_ + ahead < end_ ? text_[pos_ + ahead] : '\0';
    }
    void blanks() {
        while (pos_ < end_ && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r')) {
            ++pos_;
        }
    }
    // After a header or a value: only blanks and a comment may follow.
    bool rest_of_line(std::string_view after) {
        blanks();
        if (pos_ < end_ && text_[pos_] != '#') {
            return error(pos_, end_, "expected the end of the line after " + std::string(after),
                         "one `key = value` per line (keel.toml(5) SYNTAX)");
        }
        return true;
    }

    void line(std::size_t start, std::size_t end) {
        pos_ = start;
        end_ = end;
        blanks();
        if (pos_ == end_ || peek() == '#') {
            return;
        }
        if (peek() == '[') {
            header();
            return;
        }
        assignment(tables_.empty() ? nullptr : &tables_.back().entries);
    }

    void header() {
        const std::size_t lo = pos_;
        if (peek(1) == '[') {
            error(lo, end_, "array tables `[[...]]` are not read (keel.toml(5) SYNTAX)");
            in_table_ = false;
            return;
        }
        ++pos_;
        blanks();
        const std::size_t name_lo = pos_;
        while (pos_ < end_ && key_char(text_[pos_])) {
            ++pos_;
        }
        const std::string name(text_.substr(name_lo, pos_ - name_lo));
        blanks();
        if (name.empty() || peek() != ']') {
            error(lo, end_,
                  peek() == '.' ? "dotted table names are not read (keel.toml(5) SYNTAX)"
                                : "expected a table header: `[name]`");
            in_table_ = false;
            return;
        }
        ++pos_;
        const Span header_span = span(lo, pos_);
        if (!rest_of_line("the table header")) {
            in_table_ = false;
            return;
        }
        for (const Table& t : tables_) {
            if (t.name == name) {
                sink_->report(
                    Diagnostic(Code::D0001, header_span, "table [" + name + "] appears twice")
                        .with_label(t.span, "first here")
                        .with_help("keep one [" + name + "] table"));
                in_table_ = false;
                return;
            }
        }
        tables_.push_back(Table{name, header_span, {}});
        in_table_ = true;
    }

    // `key = value` into `into` (nullptr: before any table).
    void assignment(std::vector<Entry>* into) {
        std::optional<Entry> e = key_value('\0');
        if (!e) {
            return;
        }
        if (into == nullptr) {
            error(e->key_span.lo, e->key_span.hi,
                  "`" + e->key + "` comes before any table: put it under one, such as [package]");
            return;
        }
        if (!rest_of_line("the value")) {
            return;
        }
        if (!in_table_) {
            return; // under a header that was already reported: its keys are not judged
        }
        add(*into, std::move(*e));
    }

    bool add(std::vector<Entry>& into, Entry e) {
        for (const Entry& old : into) {
            if (old.key == e.key) {
                sink_->report(Diagnostic(Code::D0001, e.key_span, "`" + e.key + "` is given twice")
                                  .with_label(old.key_span, "first here")
                                  .with_help("keep one"));
                return false;
            }
        }
        into.push_back(std::move(e));
        return true;
    }

    // A key, `=` and a value. `closer` is `}` inside an inline table, else '\0'.
    // key_value, value and inline_table recurse at most once: an inline table holds no other.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::optional<Entry> key_value(char closer) {
        blanks();
        const std::size_t lo = pos_;
        if (peek() == '"' || peek() == '\'') {
            error(lo, lo + 1, "quoted keys are not read (keel.toml(5) SYNTAX)");
            return std::nullopt;
        }
        while (pos_ < end_ && key_char(text_[pos_])) {
            ++pos_;
        }
        if (pos_ == lo) {
            error(lo, lo + 1, "expected a key", "a key is letters, digits, `_` and `-`");
            return std::nullopt;
        }
        Entry e{std::string(text_.substr(lo, pos_ - lo)), span(lo, pos_), {}};
        blanks();
        if (peek() == '.') {
            error(lo, pos_ + 1, "dotted keys are not read (keel.toml(5) SYNTAX)",
                  "write the key under its table");
            return std::nullopt;
        }
        if (peek() != '=') {
            error(pos_, pos_ + 1, "expected `=` after `" + e.key + "`");
            return std::nullopt;
        }
        ++pos_;
        blanks();
        std::optional<Value> v = value(closer);
        if (!v) {
            return std::nullopt;
        }
        e.value.push_back(std::move(*v));
        return e;
    }

    // NOLINTNEXTLINE(misc-no-recursion): see key_value
    std::optional<Value> value(char closer) {
        const std::size_t lo = pos_;
        const char c = peek();
        if (c == '"') {
            if (peek(1) == '"' && peek(2) == '"') {
                error(lo, lo + 3, "multi-line strings are not read (keel.toml(5) SYNTAX)");
                return std::nullopt;
            }
            return string_value();
        }
        if (c == '\'') {
            error(lo, lo + 1, "literal strings ('...') are not read: use \"...\"");
            return std::nullopt;
        }
        if (c == '[') {
            error(lo, lo + 1, "arrays are not read (keel.toml(5) SYNTAX)");
            return std::nullopt;
        }
        if (c == '{') {
            if (closer == '}') {
                error(lo, lo + 1, "nested inline tables are not read (keel.toml(5) SYNTAX)");
                return std::nullopt;
            }
            return inline_table();
        }
        if (c == '-' || c == '+' || digit(c)) {
            return integer_value(closer);
        }
        std::size_t hi = pos_;
        while (hi < end_ && key_char(text_[hi])) {
            ++hi;
        }
        const std::string_view word = text_.substr(lo, hi - lo);
        if (word == "true" || word == "false") {
            pos_ = hi;
            Value v;
            v.kind = Value::Kind::Bool;
            v.boolean = word == "true";
            v.span = span(lo, hi);
            return v;
        }
        error(lo, hi > lo ? hi : lo + 1,
              lo == end_ ? "expected a value after `=`"
                         : "expected a value: a string, an integer, "
                           "`true`, `false` or `{ ... }`",
              word.empty() || lo == end_ ? ""
                                         : "a string needs quotes: \"" + std::string(word) + "\"");
        return std::nullopt;
    }

    std::optional<Value> string_value() {
        const std::size_t lo = pos_;
        ++pos_;
        Value v;
        while (true) {
            if (pos_ >= end_) {
                error(lo, end_, "unterminated string", "a string ends on its own line with `\"`");
                return std::nullopt;
            }
            const char c = text_[pos_];
            if (c == '"') {
                ++pos_;
                break;
            }
            if (c == '\\') {
                if (!escape(v.text)) {
                    return std::nullopt;
                }
                continue;
            }
            if (static_cast<unsigned char>(c) < 0x20 && c != '\t') {
                error(pos_, pos_ + 1, "a control character in a string: use an escape");
                return std::nullopt;
            }
            v.text += c;
            ++pos_;
        }
        v.kind = Value::Kind::String;
        v.span = span(lo, pos_);
        return v;
    }

    // At a `\`: appends what the escape stands for, or reports it.
    bool escape(std::string& out) {
        const std::size_t esc = pos_;
        const char n = peek(1);
        pos_ += 2;
        switch (n) {
        case '"':
        case '\\':
            out += n;
            return true;
        case 'n':
            out += '\n';
            return true;
        case 't':
            out += '\t';
            return true;
        case 'u':
            return unicode(esc, out);
        default:
            return error(esc, std::min(esc + 2, end_),
                         R"(unknown escape; the escapes are \" \\ \n \t \uXXXX)");
        }
    }

    static int hex_digit(char h) {
        if (digit(h)) {
            return h - '0';
        }
        if (h >= 'a' && h <= 'f') {
            return h - 'a' + 10;
        }
        if (h >= 'A' && h <= 'F') {
            return h - 'A' + 10;
        }
        return -1;
    }

    // After `\u`: four hex digits naming a scalar value, appended as UTF-8.
    bool unicode(std::size_t esc, std::string& out) {
        unsigned code = 0;
        for (int i = 0; i < 4; ++i, ++pos_) {
            const int d = hex_digit(peek());
            if (d < 0) {
                return error(esc, pos_ + 1, "`\\u` needs four hex digits");
            }
            code = code * 16 + static_cast<unsigned>(d);
        }
        if (code >= 0xD800 && code <= 0xDFFF) {
            return error(esc, pos_, "`\\u` cannot name a surrogate");
        }
        append_utf8(out, code);
        return true;
    }

    static void append_utf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    std::optional<Value> integer_value(char closer) {
        const std::size_t lo = pos_;
        std::size_t hi = pos_;
        while (hi < end_ && text_[hi] != ' ' && text_[hi] != '\t' && text_[hi] != '\r' &&
               text_[hi] != '#' && text_[hi] != ',' && text_[hi] != closer) {
            ++hi;
        }
        const std::string_view raw = text_.substr(lo, hi - lo);
        // Digits, an optional leading `-` (or `+`), `_` only between digits, no leading zero.
        std::string digits;
        bool ok = !raw.empty();
        std::size_t i = 0;
        bool negative = false;
        if (ok && (raw[0] == '-' || raw[0] == '+')) {
            negative = raw[0] == '-';
            i = 1;
        }
        ok = ok && i < raw.size() && digit(raw[i]);
        for (; ok && i < raw.size(); ++i) {
            if (digit(raw[i])) {
                digits += raw[i];
            } else if (raw[i] == '_' && i + 1 < raw.size() && digit(raw[i + 1]) && i > 0 &&
                       digit(raw[i - 1])) {
                continue;
            } else {
                ok = false;
            }
        }
        if (!ok) {
            const bool other = raw.find_first_of(".eE:") != std::string_view::npos;
            error(lo, hi,
                  other ? "floats and dates are not read: an integer is digits only"
                        : "`" + std::string(raw) + "` is not an integer");
            return std::nullopt;
        }
        if (digits.size() > 1 && digits[0] == '0') {
            error(lo, hi, "an integer has no leading zero");
            return std::nullopt;
        }
        std::int64_t n = 0;
        const auto [p, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), n);
        if (ec != std::errc() || p != digits.data() + digits.size()) {
            error(lo, hi, "`" + std::string(raw) + "` is too large");
            return std::nullopt;
        }
        pos_ = hi;
        Value v;
        v.kind = Value::Kind::Integer;
        v.integer = negative ? -n : n;
        v.span = span(lo, hi);
        return v;
    }

    // NOLINTNEXTLINE(misc-no-recursion): see key_value
    std::optional<Value> inline_table() {
        const std::size_t lo = pos_;
        ++pos_;
        Value v;
        v.kind = Value::Kind::Table;
        blanks();
        if (peek() == '}') {
            ++pos_;
            v.span = span(lo, pos_);
            return v;
        }
        while (true) {
            std::optional<Entry> e = key_value('}');
            if (!e) {
                return std::nullopt;
            }
            if (!add(v.table, std::move(*e))) {
                return std::nullopt;
            }
            blanks();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                break;
            }
            error(pos_, pos_ + 1,
                  pos_ >= end_ ? "unterminated inline table: it ends with `}` on its own line"
                               : "expected `,` or `}` in the inline table");
            return std::nullopt;
        }
        v.span = span(lo, pos_);
        return v;
    }
};

// ---- Step 2: the keys keel defines

constexpr std::array<std::string_view, 4> kTables{"package", "build", "proof", "deps"};
constexpr std::array<std::string_view, 3> kPackageKeys{"name", "version", "keel"};
constexpr std::array<std::string_view, 5> kBuildKeys{"target", "cc", "opt", "linker_script",
                                                     "boot"};
constexpr std::array<std::string_view, 3> kProofKeys{"solver", "timeout_ms", "jobs"};
constexpr std::array<std::string_view, 3> kTargets{"native", "freestanding-x86_64",
                                                   "freestanding-riscv64"};

// MAJOR.MINOR.PATCH (with `parts` 3) or MAJOR.MINOR (2): numbers without leading zeros; with
// `pre`, a `-<letters, digits, . and ->` suffix may follow.
bool dotted_numbers(std::string_view s, std::size_t parts, bool pre,
                    std::array<std::uint64_t, 3>& out) {
    if (pre) {
        const std::size_t dash = s.find('-');
        if (dash != std::string_view::npos) {
            const std::string_view tail = s.substr(dash + 1);
            if (tail.empty() || !std::all_of(tail.begin(), tail.end(), [](char c) {
                    return (key_char(c) && c != '_') || c == '.';
                })) {
                return false;
            }
            s = s.substr(0, dash);
        }
    }
    std::size_t left = parts;
    for (std::uint64_t& slot : std::span(out).first(parts)) {
        std::size_t n = 0;
        while (n < s.size() && digit(s[n])) {
            ++n;
        }
        if (n == 0 || (n > 1 && s[0] == '0') || n > 9) {
            return false;
        }
        std::from_chars(s.data(), s.data() + n, slot);
        s.remove_prefix(n);
        if (--left > 0) {
            if (s.empty() || s[0] != '.') {
                return false;
            }
            s.remove_prefix(1);
        }
    }
    return s.empty();
}

class Checker {
  public:
    Checker(DiagSink& sink, std::string_view keel_version)
        : sink_(&sink), keel_version_(keel_version) {}

    std::optional<Manifest> check(const std::vector<Table>& tables, FileId file) {
        Manifest m;
        const Table* package = nullptr;
        const Table* build = nullptr;
        for (const Table& t : tables) {
            if (t.name == "package") {
                package = &t;
            } else if (t.name == "build") {
                build = &t;
            } else if (t.name == "proof") {
                proof(t, m);
            } else if (t.name == "deps") {
                deps(t);
            } else {
                unknown(t.span, "table [" + t.name + "]", t.name, kTables);
            }
        }
        if (package == nullptr) {
            report(Diagnostic(Code::D0001, Span{file, 0, 0}, "keel.toml has no [package]")
                       .with_help("start it with [package], `name = \"...\"` and "
                                  "`version = \"0.1.0\"` (keel.toml(5))"));
        } else {
            this->package(*package, m);
        }
        if (build != nullptr) {
            this->build(*build, m);
        }
        return reported_ ? std::nullopt : std::optional(m);
    }

  private:
    DiagSink* sink_;
    std::string_view keel_version_;
    bool reported_ = false;

    void report(Diagnostic d) {
        reported_ = true;
        sink_->report(std::move(d));
    }
    void invalid(Span at, std::string message, std::string help = "") {
        Diagnostic d(Code::D0001, at, std::move(message));
        if (!help.empty()) {
            d.with_help(std::move(help));
        }
        report(std::move(d));
    }
    void unknown(Span at, const std::string& what, std::string_view word,
                 std::span<const std::string_view> candidates) {
        Diagnostic d(Code::D0002, at, "unknown " + what);
        const std::string hint = closest_hint(word, candidates);
        d.with_help(hint.empty() ? "see keel.toml(5) KEYS" : hint);
        report(std::move(d));
    }

    // The entry's value when it is of `kind`, else D0001.
    const Value* typed(const Entry& e, Value::Kind kind) {
        const Value& v = e.value.front();
        if (v.kind != kind) {
            invalid(v.span,
                    "`" + e.key + "` must be " + kind_name(kind) + ", not " + kind_name(v.kind));
            return nullptr;
        }
        return &v;
    }

    void package(const Table& t, Manifest& m) {
        bool name = false;
        bool version = false;
        for (const Entry& e : t.entries) {
            if (e.key == "name") {
                name = true;
                if (const Value* v = typed(e, Value::Kind::String)) {
                    if (!valid_package_name(v->text)) {
                        invalid(v->span, "`" + v->text + "` is not a package name",
                                "a letter, then letters, digits, `_` and `-`");
                    }
                    m.name = v->text;
                }
            } else if (e.key == "version") {
                version = true;
                if (const Value* v = typed(e, Value::Kind::String)) {
                    std::array<std::uint64_t, 3> parts{};
                    if (!dotted_numbers(v->text, 3, /*pre=*/true, parts)) {
                        invalid(v->span, "`" + v->text + "` is not a version",
                                "MAJOR.MINOR.PATCH, such as \"0.1.0\"");
                    }
                    m.version = v->text;
                }
            } else if (e.key == "keel") {
                if (const Value* v = typed(e, Value::Kind::String)) {
                    minimum_keel(*v);
                }
            } else {
                unknown(e.key_span, "key `" + e.key + "` in [package]", e.key, kPackageKeys);
            }
        }
        if (!name) {
            invalid(t.span, "[package] has no `name`", "add `name = \"...\"`");
        }
        if (!version) {
            invalid(t.span, "[package] has no `version`", "add `version = \"0.1.0\"`");
        }
    }

    void minimum_keel(const Value& v) {
        std::array<std::uint64_t, 3> want{};
        std::array<std::uint64_t, 3> have{};
        if (!dotted_numbers(v.text, 2, /*pre=*/false, want)) {
            invalid(v.span, "`" + v.text + "` is not a keel version",
                    "MAJOR.MINOR, such as \"0.3\"");
            return;
        }
        const std::string_view mine = keel_version_.substr(0, keel_version_.find('-'));
        if (!dotted_numbers(mine, 3, /*pre=*/false, have)) {
            return; // keel's own version is not a release (a development build): no check
        }
        if (have[0] < want[0] || (have[0] == want[0] && have[1] < want[1])) {
            invalid(v.span,
                    "this package needs keel " + v.text + " or newer; this is keel " +
                        std::string(keel_version_),
                    "use a newer keel");
        }
    }

    void build(const Table& t, Manifest& m) {
        std::vector<const Entry*> freestanding_only;
        for (const Entry& e : t.entries) {
            if (e.key == "target") {
                if (const Value* v = typed(e, Value::Kind::String)) {
                    target(*v, m);
                }
            } else if (e.key == "cc") {
                cc(e, m);
            } else if (e.key == "opt") {
                m.opt = integer_in(e, 0, 3, "0, 1, 2 or 3");
            } else if (e.key == "linker_script" || e.key == "boot") {
                if (const Value* v = typed(e, Value::Kind::String)) {
                    freestanding_only.push_back(&e);
                    (e.key == "boot" ? m.boot : m.linker_script) = v->text;
                }
            } else {
                unknown(e.key_span, "key `" + e.key + "` in [build]", e.key, kBuildKeys);
            }
        }
        if (m.target == "native") {
            for (const Entry* e : freestanding_only) {
                invalid(e->key_span, "`" + e->key + "` is for freestanding targets only",
                        "leave it out for `target = \"native\"`");
            }
            return;
        }
        for (const Entry* e : freestanding_only) {
            if (e->key == "boot" && !m.linker_script.has_value()) {
                invalid(e->key_span, "`boot` needs a `linker_script`",
                        "boot code is linked into an ELF, which takes a linker script; without "
                        "one the build is an object file");
            }
        }
    }

    void cc(const Entry& e, Manifest& m) {
        if (const Value* v = typed(e, Value::Kind::String)) {
            if (v->text.find_first_not_of(" \t") == std::string::npos) {
                invalid(v->span, "`cc` is empty", "name a C compiler, or leave `cc` out");
            } else {
                m.cc = v->text;
            }
        }
    }

    // An integer key's value when it is in [lo, hi], else D0001 saying `range`.
    std::optional<int> integer_in(const Entry& e, std::int64_t lo, std::int64_t hi,
                                  const std::string& range) {
        const Value* v = typed(e, Value::Kind::Integer);
        if (v == nullptr) {
            return std::nullopt;
        }
        if (v->integer < lo || v->integer > hi) {
            invalid(v->span,
                    "`" + e.key + "` is " + std::to_string(v->integer) + ": it must be " + range);
            return std::nullopt;
        }
        return static_cast<int>(v->integer);
    }

    void target(const Value& v, Manifest& m) {
        if (v.text == "native") {
            m.target = v.text;
            return;
        }
        if (std::find(kTargets.begin(), kTargets.end(), v.text) != kTargets.end()) {
            m.target = v.text; // keel-build(1) TARGETS
            return;
        }
        const std::string hint = closest_hint(v.text, kTargets);
        invalid(v.span, "unknown target `" + v.text + "`",
                hint.empty() ? "the targets are native, freestanding-x86_64 and "
                               "freestanding-riscv64"
                             : hint);
    }

    void proof(const Table& t, Manifest& m) {
        for (const Entry& e : t.entries) {
            if (e.key == "solver") {
                solver(e, m);
            } else if (e.key == "timeout_ms") {
                if (const auto n = integer_in(e, 1, std::numeric_limits<std::int32_t>::max(),
                                              "at least 1 (milliseconds)")) {
                    m.timeout_ms = static_cast<std::uint32_t>(*n);
                }
            } else if (e.key == "jobs") {
                if (const auto n = integer_in(e, 0, 1024, "0 (one per core) to 1024")) {
                    m.jobs = static_cast<std::uint32_t>(*n);
                }
            } else {
                unknown(e.key_span, "key `" + e.key + "` in [proof]", e.key, kProofKeys);
            }
        }
    }

    void solver(const Entry& e, Manifest& m) {
        const Value* v = typed(e, Value::Kind::String);
        if (v == nullptr) {
            return;
        }
        if (v->text == "z3" || (v->text == "cvc5" && !smt::cvc5_version().empty())) {
            m.solver = v->text;
        } else if (v->text == "cvc5") {
            invalid(v->span, "this keel is built without cvc5",
                    "use `solver = \"z3\"`, or a keel built with cvc5 (`keel --version` names it)");
        } else {
            invalid(v->span, "unknown solver `" + v->text + "`", "the solvers are z3 and cvc5");
        }
    }

    void deps(const Table& t) {
        for (const Entry& e : t.entries) {
            if (e.key != "std") {
                invalid(e.key_span,
                        "dependency `" + e.key + "`: only `std` can be a dependency yet",
                        "packages other than std wait on the package manager (keel.toml(5), "
                        "Q-04)");
                continue;
            }
            const Value* v = typed(e, Value::Kind::Table);
            if (v == nullptr) {
                continue;
            }
            bool builtin = false;
            for (const Entry& inner : v->table) {
                if (inner.key != "builtin") {
                    constexpr std::array<std::string_view, 1> kStdKeys{"builtin"};
                    unknown(inner.key_span, "key `" + inner.key + "` for `std`", inner.key,
                            kStdKeys);
                } else if (const Value* b = typed(inner, Value::Kind::Bool)) {
                    builtin = b->boolean;
                    if (!builtin) {
                        invalid(b->span, "`std` is built in: `builtin` must be true");
                    }
                }
            }
            if (v->table.empty()) {
                invalid(v->span, "`std` needs `builtin = true`",
                        "write `std = { builtin = true }`");
            }
        }
    }
};

} // namespace

bool valid_package_name(std::string_view name) {
    return !name.empty() &&
           ((name[0] >= 'a' && name[0] <= 'z') || (name[0] >= 'A' && name[0] <= 'Z')) &&
           std::all_of(name.begin(), name.end(), key_char);
}

std::optional<Manifest> read_manifest(std::string_view text, FileId file, DiagSink& sink,
                                      std::string_view keel_version) {
    const std::size_t before = sink.error_count();
    const std::vector<Table> tables = Reader(text, file, sink).read();
    const bool syntax_ok = sink.error_count() == before;
    const std::optional<Manifest> m = Checker(sink, keel_version).check(tables, file);
    return syntax_ok ? m : std::nullopt;
}

std::string new_manifest(std::string_view name, std::string_view keel_version,
                         std::string_view target) {
    const std::size_t second_dot = keel_version.find('.', keel_version.find('.') + 1);
    const std::string_view major_minor = keel_version.substr(0, second_dot);
    std::string out;
    out += "# keel.toml(5). Unknown keys are errors, so a typo cannot change a build.\n";
    out += "[package]\n";
    out += "name = \"" + std::string(name) + "\"\n";
    out += "version = \"0.1.0\"\n";
    out += "keel = \"" + std::string(major_minor) + "\"\n";
    out += "\n[build]\n";
    out += "target = \"" + std::string(target) + "\"\n";
    out += "\n[deps]\n";
    out += "std = { builtin = true }\n";
    return out;
}

} // namespace keel::driver
