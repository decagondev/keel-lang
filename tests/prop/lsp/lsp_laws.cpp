// Laws of keel lsp's protocol pieces (keel-lsp(1), KEEL-102), on generated values and texts.
//   LSP-001  JSON: reading what dump writes gives the value back, and writing it again the same
//            text; reading any text is total (a value or a refusal, never a crash)
//   LSP-002  positions: for every offset on a character boundary of any text (any line breaks,
//            any UTF-8, invalid and incomplete sequences too: each of their bytes alone),
//            offset(position(o)) is o in UTF-16 and in UTF-8, and positions rise with offsets;
//            an offset inside a character has that character's position
#include "keel/lsp.h"
#include "law.h"

#include <cstdint>
#include <string>
#include <vector>

namespace {

using keel::lsp::Encoding;
using keel::lsp::Json;
using keel::lsp::LineIndex;
using keel::lsp::Position;

// Strings with the characters JSON escapes, and every length of UTF-8.
rc::Gen<std::string> text() {
    static const std::vector<std::string> pieces{"a",
                                                 "Z",
                                                 "0",
                                                 " ",
                                                 "\"",
                                                 "\\",
                                                 "/",
                                                 "\n",
                                                 "\r",
                                                 "\t",
                                                 "\b",
                                                 "\x01",
                                                 "\x1f",
                                                 "é",
                                                 "€",
                                                 "😀",
                                                 "\xF4\x8F\xBF\xBF",
                                                 "{",
                                                 "}",
                                                 "[",
                                                 "]",
                                                 ":",
                                                 ","};
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(pieces)),
                        [](const std::vector<std::string>& v) {
                            std::string s;
                            for (const std::string& p : v) {
                                s += p;
                            }
                            return s;
                        });
}

// NOLINTNEXTLINE(misc-no-recursion): bounded by depth
rc::Gen<Json> value(int depth) {
    std::vector<std::pair<std::uint32_t, rc::Gen<Json>>> choices{
        {1, rc::gen::just(Json())},
        {1, rc::gen::map(rc::gen::arbitrary<bool>(), [](bool b) { return Json(b); })},
        {2,
         rc::gen::map(rc::gen::arbitrary<std::int64_t>(), [](std::int64_t i) { return Json(i); })},
        {1, rc::gen::map(rc::gen::arbitrary<double>(),
                         [](double d) { return std::isfinite(d) ? Json(d) : Json(0.5); })},
        {2, rc::gen::map(text(), [](std::string s) { return Json(std::move(s)); })},
    };
    if (depth > 0) {
        choices.emplace_back(
            2, rc::gen::map(
                   rc::gen::container<std::vector<Json>>(rc::gen::resize(4, value(depth - 1))),
                   [](std::vector<Json> v) { return Json(Json::Array(std::move(v))); }));
        choices.emplace_back(
            2, rc::gen::map(rc::gen::container<std::vector<std::pair<std::string, Json>>>(
                                rc::gen::resize(4, rc::gen::pair(text(), value(depth - 1)))),
                            [](const std::vector<std::pair<std::string, Json>>& members) {
                                Json o(Json::Object{});
                                for (const auto& [k, v] : members) {
                                    o.set(k, v); // keys unique, as an object's are
                                }
                                return o;
                            }));
    }
    std::vector<rc::Gen<Json>> weighted; // each choice as many times as its weight
    for (const auto& [w, g] : choices) {
        for (std::uint32_t i = 0; i < w; ++i) {
            weighted.push_back(g);
        }
    }
    return rc::gen::mapcat(rc::gen::inRange<std::size_t>(0, weighted.size()),
                           [weighted](std::size_t k) { return weighted[k]; });
}

// Texts of lines: every kind of line break, multi-byte characters, and bytes that start none.
rc::Gen<std::string> lines() {
    static const std::vector<std::string> pieces{"a",    "b",        " ",    "\n", "\r\n",
                                                 "\r",   "é",        "€",    "😀", "\x80",
                                                 "\xC3", "\xF0\x9F", "\xFF", "\t"};
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(pieces)),
                        [](const std::vector<std::string>& v) {
                            std::string s;
                            for (const std::string& p : v) {
                                s += p;
                            }
                            return s;
                        });
}

// The character boundaries of `s`: a lead byte and the continuation bytes it promises, when
// they all follow on its line; any other byte alone.
std::vector<std::uint32_t> boundaries(const std::string& s) {
    std::vector<std::uint32_t> out;
    std::uint32_t at = 0;
    while (at <= s.size()) {
        out.push_back(at);
        if (at == s.size()) {
            break;
        }
        const auto lead = static_cast<unsigned char>(s[at]);
        std::uint32_t n = 1;
        if (lead >= 0xF0 && lead < 0xF8) {
            n = 4;
        } else if (lead >= 0xE0 && lead < 0xF0) {
            n = 3;
        } else if (lead >= 0xC0 && lead < 0xE0) {
            n = 2;
        }
        for (std::uint32_t i = 1; i < n; ++i) {
            if (at + i >= s.size() || (static_cast<unsigned char>(s[at + i]) & 0xC0U) != 0x80U) {
                n = 1;
            }
        }
        at += n;
    }
    return out;
}

bool before(Position a, Position b) {
    return a.line < b.line || (a.line == b.line && a.character <= b.character);
}

} // namespace

LAW("LSP-001", "json: dump then parse is the identity, and dump is stable", [] {
    const Json v = *value(3);
    const std::string once = keel::lsp::dump(v);
    std::string why;
    const std::optional<Json> back = keel::lsp::parse_json(once, &why);
    RC_ASSERT(back.has_value());
    RC_ASSERT(*back == v);
    RC_ASSERT(keel::lsp::dump(*back) == once);
});

LAW("LSP-001", "json: parsing any text gives a value or a refusal, and a value round-trips", [] {
    const std::string t = *text();
    const std::optional<Json> v = keel::lsp::parse_json(t);
    if (v) {
        RC_ASSERT(keel::lsp::parse_json(keel::lsp::dump(*v)) == v);
    }
});

LAW("LSP-002", "positions: offset(position(o)) == o on character boundaries, rising", [] {
    const std::string s = *lines();
    const LineIndex idx(s);
    const std::vector<std::uint32_t> at = boundaries(s);
    for (const Encoding enc : {Encoding::Utf16, Encoding::Utf8}) {
        for (std::size_t i = 0; i + 1 < at.size(); ++i) { // inside a character: its start
            for (std::uint32_t o = at[i] + 1; o < at[i + 1]; ++o) {
                RC_ASSERT(idx.position(o, enc) == idx.position(at[i], enc));
            }
        }
        Position last{0, 0};
        for (const std::uint32_t o : at) {
            const Position p = idx.position(o, enc);
            RC_ASSERT(before(last, p));
            last = p;
            const bool in_break = o > 0 && s[o - 1] == '\r' && o < s.size() && s[o] == '\n';
            if (!in_break) { // between \r and \n is no position of its own: it is the line's end
                RC_ASSERT(idx.offset(p, enc) == o);
            }
        }
    }
});
