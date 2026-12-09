// JSON values, parsed and written (RFC 8259), for JSON-RPC (keel-lsp(1), KEEL-102).
#include "keel/lsp.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>

namespace keel::lsp {

std::optional<double> Json::number() const {
    if (const auto* i = std::get_if<std::int64_t>(&v_)) {
        return static_cast<double>(*i);
    }
    if (const auto* d = std::get_if<double>(&v_)) {
        return *d;
    }
    return std::nullopt;
}

const Json* Json::get(std::string_view key) const {
    const Object* o = object();
    if (o == nullptr) {
        return nullptr;
    }
    for (const auto& [k, v] : *o) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

Json& Json::set(std::string key, Json value) {
    auto& o = std::get<Object>(v_);
    for (auto& [k, v] : o) {
        if (k == key) {
            v = std::move(value);
            return *this;
        }
    }
    o.emplace_back(std::move(key), std::move(value));
    return *this;
}

namespace {

constexpr std::size_t kMaxDepth = 512;

class Parser {
  public:
    explicit Parser(std::string_view text) : s_(text) {}

    std::optional<Json> document(std::string* error) {
        std::optional<Json> v = value(0);
        space();
        if (v && at_ != s_.size()) {
            fail("text after the value");
            v.reset();
        }
        if (!v && error != nullptr) {
            *error = why_ + " at byte " + std::to_string(at_);
        }
        return v;
    }

  private:
    void fail(std::string why) {
        if (why_.empty()) {
            why_ = std::move(why);
        }
    }

    void space() {
        while (at_ < s_.size() &&
               (s_[at_] == ' ' || s_[at_] == '\t' || s_[at_] == '\n' || s_[at_] == '\r')) {
            ++at_;
        }
    }

    bool word(std::string_view w) {
        if (s_.substr(at_, w.size()) != w) {
            fail("an unknown word");
            return false;
        }
        at_ += w.size();
        return true;
    }

    // NOLINTNEXTLINE(misc-no-recursion): nesting, bounded by kMaxDepth
    std::optional<Json> value(std::size_t depth) {
        if (depth > kMaxDepth) {
            fail("nesting deeper than 512");
            return std::nullopt;
        }
        space();
        if (at_ == s_.size()) {
            fail("the end, where a value should be");
            return std::nullopt;
        }
        switch (s_[at_]) {
        case '{':
            return object(depth);
        case '[':
            return array(depth);
        case '"': {
            std::optional<std::string> str = string();
            return str ? std::optional<Json>(std::move(*str)) : std::nullopt;
        }
        case 't':
            return word("true") ? std::optional<Json>(true) : std::nullopt;
        case 'f':
            return word("false") ? std::optional<Json>(false) : std::nullopt;
        case 'n':
            return word("null") ? std::optional<Json>(nullptr) : std::nullopt;
        default:
            return number();
        }
    }

    // A key given twice keeps its first place and its last value, as most readers do.
    static void put(Json::Object& members, std::string key, Json v) {
        for (auto& [k, old] : members) {
            if (k == key) {
                old = std::move(v);
                return;
            }
        }
        members.emplace_back(std::move(key), std::move(v));
    }

    // NOLINTNEXTLINE(misc-no-recursion): nesting, bounded by kMaxDepth
    std::optional<Json> object(std::size_t depth) {
        ++at_; // {
        Json::Object members;
        space();
        if (at_ < s_.size() && s_[at_] == '}') {
            ++at_;
            return Json(std::move(members));
        }
        while (true) {
            space();
            if (at_ == s_.size() || s_[at_] != '"') {
                fail("a key that is not a string");
                return std::nullopt;
            }
            std::optional<std::string> key = string();
            if (!key) {
                return std::nullopt;
            }
            space();
            if (at_ == s_.size() || s_[at_] != ':') {
                fail("no `:` after a key");
                return std::nullopt;
            }
            ++at_;
            std::optional<Json> v = value(depth + 1);
            if (!v) {
                return std::nullopt;
            }
            put(members, std::move(*key), std::move(*v));
            space();
            if (at_ < s_.size() && s_[at_] == ',') {
                ++at_;
                continue;
            }
            if (at_ < s_.size() && s_[at_] == '}') {
                ++at_;
                return Json(std::move(members));
            }
            fail("no `,` or `}` after a member");
            return std::nullopt;
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion): nesting, bounded by kMaxDepth
    std::optional<Json> array(std::size_t depth) {
        ++at_; // [
        Json::Array items;
        space();
        if (at_ < s_.size() && s_[at_] == ']') {
            ++at_;
            return Json(std::move(items));
        }
        while (true) {
            std::optional<Json> v = value(depth + 1);
            if (!v) {
                return std::nullopt;
            }
            items.push_back(std::move(*v));
            space();
            if (at_ < s_.size() && s_[at_] == ',') {
                ++at_;
                continue;
            }
            if (at_ < s_.size() && s_[at_] == ']') {
                ++at_;
                return Json(std::move(items));
            }
            fail("no `,` or `]` after an element");
            return std::nullopt;
        }
    }

    std::optional<std::uint32_t> hex4() {
        if (at_ + 4 > s_.size()) {
            fail("a short \\u escape");
            return std::nullopt;
        }
        std::uint32_t v = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            const char c = s_[at_ + i];
            v <<= 4U;
            if (c >= '0' && c <= '9') {
                v |= static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                v |= static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                v |= static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                fail("a \\u escape that is not hex");
                return std::nullopt;
            }
        }
        at_ += 4;
        return v;
    }

    static void utf8(std::string& out, std::uint32_t cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0U | (cp >> 6U));
            out += static_cast<char>(0x80U | (cp & 0x3FU));
        } else if (cp < 0x10000) {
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

    // One \u escape, a surrogate pair joined; a lone surrogate is U+FFFD.
    bool unicode(std::string& out) {
        std::optional<std::uint32_t> cp = hex4();
        if (!cp) {
            return false;
        }
        if (*cp >= 0xD800 && *cp < 0xDC00 && s_.substr(at_, 2) == "\\u") {
            const std::size_t back = at_;
            at_ += 2;
            const std::optional<std::uint32_t> lo = hex4();
            if (!lo) {
                return false;
            }
            if (*lo >= 0xDC00 && *lo < 0xE000) {
                utf8(out, 0x10000 + ((*cp - 0xD800) << 10U) + (*lo - 0xDC00));
                return true;
            }
            at_ = back; // not its pair: read on its own
        }
        utf8(out, *cp >= 0xD800 && *cp < 0xE000 ? 0xFFFD : *cp);
        return true;
    }

    std::optional<std::string> string() {
        ++at_; // "
        std::string out;
        while (at_ < s_.size()) {
            const char c = s_[at_++];
            if (c == '"') {
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                fail("a control character in a string");
                return std::nullopt;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ == s_.size()) {
                break;
            }
            const char e = s_[at_++];
            static constexpr std::string_view kFrom = "\"\\/bfnrt";
            static constexpr std::string_view kTo = "\"\\/\b\f\n\r\t";
            if (const std::size_t k = kFrom.find(e); k != std::string_view::npos) {
                out += kTo[k];
            } else if (e != 'u' || !unicode(out)) {
                fail("a bad escape");
                return std::nullopt;
            }
        }
        fail("a string with no end");
        return std::nullopt;
    }

    std::optional<Json> number() {
        const std::size_t from = at_;
        const auto digits = [&] {
            const std::size_t d = at_;
            while (at_ < s_.size() && s_[at_] >= '0' && s_[at_] <= '9') {
                ++at_;
            }
            return at_ - d;
        };
        if (at_ < s_.size() && s_[at_] == '-') {
            ++at_;
        }
        const std::size_t int_from = at_;
        if (digits() == 0 || (s_[int_from] == '0' && at_ - int_from > 1)) {
            fail("a bad number");
            return std::nullopt;
        }
        bool integral = true;
        if (at_ < s_.size() && s_[at_] == '.') {
            ++at_;
            integral = false;
            if (digits() == 0) {
                fail("a bad number");
                return std::nullopt;
            }
        }
        if (at_ < s_.size() && (s_[at_] == 'e' || s_[at_] == 'E')) {
            ++at_;
            integral = false;
            if (at_ < s_.size() && (s_[at_] == '+' || s_[at_] == '-')) {
                ++at_;
            }
            if (digits() == 0) {
                fail("a bad number");
                return std::nullopt;
            }
        }
        const std::string_view text = s_.substr(from, at_ - from);
        if (integral) {
            std::int64_t i = 0;
            const auto r = std::from_chars(text.data(), text.data() + text.size(), i);
            if (r.ec == std::errc() && r.ptr == text.data() + text.size()) {
                return Json(i);
            }
        }
        const std::string copy(text); // strtod wants a terminated string
        return Json(std::strtod(copy.c_str(), nullptr));
    }

    std::string_view s_;
    std::size_t at_ = 0;
    std::string why_;
};

void write_string(std::string& out, std::string_view s) {
    out += '"';
    for (const char ch : s) {
        const auto u = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (ch == '\n') {
            out += "\\n";
        } else if (ch == '\t') {
            out += "\\t";
        } else if (ch == '\r') {
            out += "\\r";
        } else if (u < 0x20) {
            static constexpr std::string_view kHex = "0123456789abcdef";
            out += "\\u00";
            out += kHex[u >> 4U];
            out += kHex[u & 0xFU];
        } else {
            out += ch;
        }
    }
    out += '"';
}

// NOLINTNEXTLINE(misc-no-recursion): nesting
void write(std::string& out, const Json& v) {
    switch (v.kind()) {
    case Json::Kind::Null:
        out += "null";
        return;
    case Json::Kind::Bool:
        out += *v.boolean() ? "true" : "false";
        return;
    case Json::Kind::Int:
        out += std::to_string(*v.integer());
        return;
    case Json::Kind::Number: {
        const double d = v.number().value_or(0.0);
        if (!std::isfinite(d)) {
            out += "null";
            return;
        }
        std::array<char, 32> buf{};
        const auto r = std::to_chars(buf.data(), buf.data() + buf.size(), d);
        const std::string_view text(buf.data(), static_cast<std::size_t>(r.ptr - buf.data()));
        out += text;
        if (text.find_first_of(".e") == std::string_view::npos) {
            out += ".0"; // still a Number when read back, not an Int
        }
        return;
    }
    case Json::Kind::String:
        write_string(out, *v.string());
        return;
    case Json::Kind::Array: {
        out += '[';
        bool first = true;
        for (const Json& e : *v.array()) {
            out += first ? "" : ",";
            first = false;
            write(out, e);
        }
        out += ']';
        return;
    }
    case Json::Kind::Object: {
        out += '{';
        bool first = true;
        for (const auto& [k, e] : *v.object()) {
            out += first ? "" : ",";
            first = false;
            write_string(out, k);
            out += ':';
            write(out, e);
        }
        out += '}';
        return;
    }
    }
}

} // namespace

std::optional<Json> parse_json(std::string_view text, std::string* error) {
    return Parser(text).document(error);
}

std::string dump(const Json& value) {
    std::string out;
    write(out, value);
    return out;
}

} // namespace keel::lsp
