#include "keel/support.h"

#include <mutex>

namespace keel {
namespace {

bool is_continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U;
}

} // namespace

struct SourceMap::File {
    std::string path;
    std::string text;
    mutable std::once_flag once;
    mutable std::vector<std::uint32_t> line_starts; // offset of each line's first byte

    const std::vector<std::uint32_t>& lines() const {
        std::call_once(once, [this] {
            line_starts.push_back(0);
            for (std::uint32_t i = 0; i < text.size(); ++i) {
                if (text[i] == '\n') {
                    line_starts.push_back(i + 1);
                }
            }
        });
        return line_starts;
    }

    // End of a 1-based line: the offset of its '\n', or end of text for the last line.
    std::uint32_t line_end(std::uint32_t line) const {
        const auto& starts = lines();
        return line < starts.size() ? starts[line] - 1 : static_cast<std::uint32_t>(text.size());
    }
};

SourceMap::SourceMap() = default;
SourceMap::SourceMap(SourceMap&&) noexcept = default;
SourceMap& SourceMap::operator=(SourceMap&&) noexcept = default;
SourceMap::~SourceMap() = default;

FileId SourceMap::add(std::string path, std::string text) {
    KEEL_ASSERT(text.size() < std::numeric_limits<std::uint32_t>::max(), "file too large for Span");
    files_.push_back(std::make_unique<File>());
    files_.back()->path = std::move(path);
    files_.back()->text = std::move(text);
    return FileId{static_cast<FileId::Raw>(files_.size() - 1)};
}

const SourceMap::File& SourceMap::get(FileId file) const {
    KEEL_ASSERT(file.valid() && file.raw() < files_.size(), "FileId from another SourceMap?");
    return *files_[file.raw()];
}

std::string_view SourceMap::path(FileId file) const {
    return get(file).path;
}
std::string_view SourceMap::text(FileId file) const {
    return get(file).text;
}

std::uint32_t SourceMap::line_count(FileId file) const {
    return static_cast<std::uint32_t>(get(file).lines().size());
}

// Columns: the line start always counts as a character position (even if it is a stray
// continuation byte); after it, every non-continuation byte starts a new character.
LineCol SourceMap::line_col(FileId file, std::uint32_t offset) const {
    const File& f = get(file);
    KEEL_ASSERT(offset <= f.text.size(), "offset past end of file");
    const auto& starts = f.lines();
    const auto line_index = static_cast<std::uint32_t>(
        std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin() - 1);
    const std::uint32_t start = starts[line_index];
    while (offset > start && offset < f.text.size() && is_continuation(f.text[offset])) {
        --offset; // inside a multi-byte character: report that character
    }
    std::uint32_t col = 1;
    for (std::uint32_t i = start; i < offset; ++i) {
        if (i == start || !is_continuation(f.text[i])) {
            ++col;
        }
    }
    return {line_index + 1, col};
}

std::optional<std::uint32_t> SourceMap::offset(FileId file, LineCol pos) const {
    const File& f = get(file);
    if (pos.line == 0 || pos.col == 0 || pos.line > f.lines().size()) {
        return std::nullopt;
    }
    const std::uint32_t end = f.line_end(pos.line);
    std::uint32_t at = f.lines()[pos.line - 1];
    for (std::uint32_t remaining = pos.col - 1; remaining > 0; --remaining) {
        if (at >= end) {
            return std::nullopt;
        }
        ++at;
        while (at < end && is_continuation(f.text[at])) {
            ++at;
        }
    }
    return at;
}

std::string_view SourceMap::line_text(FileId file, std::uint32_t line) const {
    const File& f = get(file);
    KEEL_ASSERT(line >= 1 && line <= f.lines().size(), "line out of range");
    const std::uint32_t start = f.lines()[line - 1];
    std::uint32_t end = f.line_end(line);
    if (end > start && f.text[end - 1] == '\r' && end < f.text.size()) {
        --end;
    }
    return std::string_view(f.text).substr(start, end - start);
}

} // namespace keel
