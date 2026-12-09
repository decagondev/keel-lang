// keel-trusted(7) INLINE ASSEMBLY: reading an asm template's operand references (KEEL-082).
#include "keel/hir.h"

#include <cstdint>
#include <string>

namespace keel::hir {

namespace {

// `cp` in UTF-8 (the lexer allowed only scalar values).
void utf8(std::uint32_t cp, std::string& bytes) {
    if (cp < 0x80) {
        bytes += static_cast<char>(cp);
    } else if (cp < 0x800) {
        bytes += static_cast<char>(0xC0 | (cp >> 6));
        bytes += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        bytes += static_cast<char>(0xE0 | (cp >> 12));
        bytes += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        bytes += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        bytes += static_cast<char>(0xF0 | (cp >> 18));
        bytes += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        bytes += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        bytes += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// What `{inside}` refers to, after operand `last`: set n, or say why it is malformed.
std::optional<std::string> placeholder(std::string_view inside, std::int64_t last,
                                       std::size_t operands, std::int64_t& n) {
    n = last + 1;
    if (!inside.empty()) {
        n = 0;
        for (const char d : inside) {
            if (d < '0' || d > '9' || n > 1000) {
                return "`{" + std::string(inside) + "}`: an operand is `{}` or `{n}`";
            }
            n = n * 10 + (d - '0');
        }
    }
    if (n >= static_cast<std::int64_t>(operands)) {
        return "`{" + std::string(inside) + "}` names operand " + std::to_string(n) +
               ", and the asm has " + std::to_string(operands) +
               (operands == 1 ? " operand" : " operands") + " (clobbers not counted)";
    }
    return std::nullopt;
}

} // namespace

// The bytes of a Keel string literal's token text (quotes and keel-lexical(7) escapes), which the
// lexer has already checked.
std::string string_bytes(std::string_view token) {
    std::string bytes;
    const std::string_view body = token.size() >= 2 ? token.substr(1, token.size() - 2) : "";
    const auto hex = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (body[i] != '\\' || i + 1 == body.size()) {
            bytes += body[i];
            continue;
        }
        const char e = body[++i];
        if (e == 'n') {
            bytes += '\n';
        } else if (e == 'r') {
            bytes += '\r';
        } else if (e == 't') {
            bytes += '\t';
        } else if (e == '0') {
            bytes += '\0';
        } else if (e == 'x' && i + 2 < body.size()) {
            bytes += static_cast<char>(hex(body[i + 1]) * 16 + hex(body[i + 2]));
            i += 2;
        } else if (e == 'u' && i + 1 < body.size() && body[i + 1] == '{') {
            std::uint32_t cp = 0;
            i += 2;
            while (i < body.size() && body[i] != '}') {
                cp = cp * 16 + static_cast<std::uint32_t>(hex(body[i++]));
            }
            utf8(cp, bytes);
        } else {
            bytes += e; // \\ \" \'
        }
    }
    return bytes;
}

std::optional<std::string> split_asm(std::string_view tmpl, std::size_t operands,
                                     std::vector<AsmPiece>& pieces) {
    pieces.clear();
    std::string text;
    std::int64_t last = -1;
    const auto flush = [&] {
        if (!text.empty()) {
            pieces.push_back(AsmPiece{.text = text, .operand = -1});
            text.clear();
        }
    };
    for (std::size_t i = 0; i < tmpl.size(); ++i) {
        const char c = tmpl[i];
        if (c == '}') {
            if (i + 1 < tmpl.size() && tmpl[i + 1] == '}') {
                text += '}';
                ++i;
                continue;
            }
            return "a lone `}`: write `}}` for a brace";
        }
        if (c != '{') {
            text += c;
            continue;
        }
        if (i + 1 < tmpl.size() && tmpl[i + 1] == '{') {
            text += '{';
            ++i;
            continue;
        }
        const std::size_t close = tmpl.find('}', i + 1);
        if (close == std::string_view::npos) {
            return "an unclosed `{`: an operand is `{}` or `{n}`, and a brace is `{{`";
        }
        const std::string_view inside = tmpl.substr(i + 1, close - i - 1);
        std::int64_t n = 0;
        if (auto why = placeholder(inside, last, operands, n)) {
            return why;
        }
        flush();
        pieces.push_back(AsmPiece{.text = {}, .operand = static_cast<std::int32_t>(n)});
        last = n;
        i = close;
    }
    flush();
    return std::nullopt;
}

} // namespace keel::hir
