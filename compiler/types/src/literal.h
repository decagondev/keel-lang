// literal.h: private to keel_types. Integer literal values, shared by the checker and lowering.
#pragma once

#include "keel/types.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace keel::types {

struct Literal {
    std::uint64_t value = 0;
    bool overflow = false;         // more than 64 bits: fits nothing
    std::optional<IntKind> suffix; // 255u8
};

// The value and suffix of an integer literal's text (keel-lexical(7)): `0x` / `0o` / `0b` prefixes,
// `_` separators, and a type suffix. No digit in any base is `u` or `i`, so a suffix starts at the
// first of them (not the last: `usize` has an `i` of its own, BUG-0025).
inline Literal parse_int(std::string_view text) {
    Literal lit;
    unsigned base = 10;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'o' || text[1] == 'b')) {
        base = 2;
        if (text[1] == 'x') {
            base = 16;
        } else if (text[1] == 'o') {
            base = 8;
        }
        text.remove_prefix(2);
    }
    if (const auto at = text.find_first_of("ui"); at != std::string_view::npos) {
        lit.suffix = int_kind(text.substr(at));
        text = text.substr(0, at);
    }
    for (const char c : text) {
        if (c == '_') {
            continue;
        }
        unsigned digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<unsigned>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<unsigned>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<unsigned>(c - 'A' + 10);
        }
        if (lit.value > (UINT64_MAX - digit) / base) {
            lit.overflow = true;
            return lit;
        }
        lit.value = lit.value * base + digit;
    }
    return lit;
}

} // namespace keel::types
