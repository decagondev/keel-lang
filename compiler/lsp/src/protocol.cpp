// The base protocol's framing, positions in a text, and file URIs (keel-lsp(1), KEEL-102).
#include "keel/lsp.h"

#include <algorithm>
#include <istream>
#include <ostream>

namespace keel::lsp {

// ---- Framing

namespace {

constexpr std::size_t kMaxContent = std::size_t{64} << 20U; // 64 MiB

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

} // namespace

namespace {

enum class Header : std::uint8_t { Other, Length, Bad };

// One header line: Content-Length (its value in `length`), another header, or one keel cannot
// read (no `:`, or a length that is no number or more than kMaxContent).
Header header(std::string_view line, std::size_t& length) {
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
        return Header::Bad;
    }
    if (lower(line.substr(0, colon)) != "content-length") {
        return Header::Other;
    }
    std::string_view v = line.substr(colon + 1);
    v.remove_prefix(std::min(v.find_first_not_of(' '), v.size()));
    std::size_t n = 0;
    for (const char c : v) {
        if (c < '0' || c > '9') {
            return Header::Bad;
        }
        n = n * 10 + static_cast<std::size_t>(c - '0');
        if (n > kMaxContent) {
            return Header::Bad;
        }
    }
    length = n;
    return v.empty() ? Header::Bad : Header::Length;
}

} // namespace

std::optional<std::string> read_message(std::istream& in) {
    std::optional<std::size_t> length;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() && length) {
            std::string content(*length, '\0');
            in.read(content.data(), static_cast<std::streamsize>(*length));
            if (static_cast<std::size_t>(in.gcount()) != *length) {
                return std::nullopt;
            }
            return content;
        }
        if (line.empty()) {
            continue; // blank lines between messages are no header
        }
        std::size_t n = 0;
        const Header h = header(line, n);
        if (h == Header::Bad) {
            return std::nullopt;
        }
        if (h == Header::Length) {
            length = n;
        }
    }
    return std::nullopt;
}

void write_message(std::ostream& out, std::string_view content) {
    out << "Content-Length: " << content.size() << "\r\n\r\n" << content;
    out.flush();
}

// ---- Positions

namespace {

// The length in bytes of the UTF-8 character at text[at], within text[.., to): what its lead
// byte says, when that many continuation bytes follow; else 1, so every byte belongs to exactly
// one character and none spans a line break.
std::uint32_t lead_len(unsigned char lead) {
    if (lead >= 0xF0 && lead < 0xF8) {
        return 4;
    }
    if (lead >= 0xE0 && lead < 0xF0) {
        return 3;
    }
    return lead >= 0xC0 && lead < 0xE0 ? 2 : 1;
}

std::uint32_t char_len(std::string_view text, std::uint32_t at, std::uint32_t to) {
    const std::uint32_t n = lead_len(static_cast<unsigned char>(text[at]));
    if (at + n > to) {
        return 1;
    }
    for (std::uint32_t i = 1; i < n; ++i) {
        if ((static_cast<unsigned char>(text[at + i]) & 0xC0U) != 0x80U) {
            return 1;
        }
    }
    return n;
}

// The characters of text[from, to), split as char_len says, each with its length.
template <class F>
void each_char(std::string_view text, std::uint32_t from, std::uint32_t to, const F& f) {
    std::uint32_t at = from;
    while (at < to) {
        const std::uint32_t n = char_len(text, at, to);
        if (!f(at, n)) {
            return;
        }
        at += n;
    }
}

std::uint32_t units(std::uint32_t bytes, Encoding enc) {
    if (enc == Encoding::Utf8) {
        return bytes;
    }
    return bytes == 4 ? 2 : 1; // UTF-16: a surrogate pair beyond the BMP
}

} // namespace

LineIndex::LineIndex(std::string text) : text_(std::move(text)) {
    starts_.push_back(0);
    for (std::uint32_t i = 0; i < text_.size(); ++i) {
        if (text_[i] == '\n' ||
            (text_[i] == '\r' && (i + 1 == text_.size() || text_[i + 1] != '\n'))) {
            starts_.push_back(i + 1);
        }
    }
}

std::uint32_t LineIndex::line_end(std::size_t line) const {
    std::uint32_t end =
        line + 1 < starts_.size() ? starts_[line + 1] : static_cast<std::uint32_t>(text_.size());
    if (end > starts_[line] && line + 1 < starts_.size()) {
        --end; // the \n or lone \r
        if (end > starts_[line] && text_[end] == '\n' && text_[end - 1] == '\r') {
            --end;
        }
    }
    return end;
}

Position LineIndex::position(std::uint32_t offset, Encoding enc) const {
    offset = std::min(offset, static_cast<std::uint32_t>(text_.size()));
    const auto it = std::upper_bound(starts_.begin(), starts_.end(), offset);
    const auto line = static_cast<std::size_t>(it - starts_.begin()) - 1;
    const std::uint32_t end = std::max(line_end(line), starts_[line]);
    std::uint32_t character = 0; // an offset inside the line break is the line's end
    each_char(text_, starts_[line], end, [&](std::uint32_t at, std::uint32_t n) {
        if (at + n > offset) {
            return false; // the character holds the offset, or starts at it: stop at its start
        }
        character += units(n, enc);
        return true;
    });
    return {static_cast<std::uint32_t>(line), character};
}

std::uint32_t LineIndex::offset(Position pos, Encoding enc) const {
    if (pos.line >= starts_.size()) {
        return static_cast<std::uint32_t>(text_.size());
    }
    const std::uint32_t end = line_end(pos.line);
    std::uint32_t at = starts_[pos.line];
    std::uint32_t seen = 0;
    each_char(text_, starts_[pos.line], end, [&](std::uint32_t from, std::uint32_t n) {
        const std::uint32_t u = units(n, enc);
        if (seen + u > pos.character) {
            at = from; // the character holds the position: its start
            return false;
        }
        seen += u;
        at = from + n;
        return true;
    });
    return at;
}

// ---- URIs

std::optional<std::string> uri_to_path(std::string_view uri) {
    constexpr std::string_view kScheme = "file://";
    if (uri.size() < kScheme.size() || lower(uri.substr(0, kScheme.size())) != kScheme) {
        return std::nullopt;
    }
    std::string_view rest = uri.substr(kScheme.size());
    if (const std::size_t slash = rest.find('/'); slash != 0) {
        if (slash == std::string_view::npos || rest.substr(0, slash) != "localhost") {
            return std::nullopt; // another host's file
        }
        rest = rest.substr(slash);
    }
    std::string out;
    const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
            return c - 'A' + 10;
        }
        return -1;
    };
    for (std::size_t i = 0; i < rest.size(); ++i) {
        if (rest[i] == '?' || rest[i] == '#') {
            break;
        }
        if (rest[i] == '%' && i + 2 < rest.size() && hex(rest[i + 1]) >= 0 &&
            hex(rest[i + 2]) >= 0) {
            out += static_cast<char>(hex(rest[i + 1]) * 16 + hex(rest[i + 2]));
            i += 2;
        } else {
            out += rest[i];
        }
    }
    return out;
}

std::string path_to_uri(std::string_view path) {
    static constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out = "file://";
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~' ||
                           c == '/';
        if (plain) {
            out += c;
        } else {
            out += '%';
            out += kHex[u >> 4U];
            out += kHex[u & 0xFU];
        }
    }
    return out;
}

} // namespace keel::lsp
