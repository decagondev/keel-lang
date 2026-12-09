// keel explain's view of keel-errors(7) (KEEL-103): one entry, as plain text.
#include "errors_manual.h"

#include <string>
#include <vector>

namespace keel::driver {

namespace {

// Markdown to terminal text, for one line: `**x**` is `x`, `[text](target)` is `text`.
std::string plain(std::string_view line) {
    std::string out;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line.substr(i, 2) == "**") {
            ++i;
            continue;
        }
        if (line[i] == '[') {
            const std::size_t close = line.find("](", i);
            const std::size_t end = close == std::string_view::npos ? close : line.find(')', close);
            if (end != std::string_view::npos) {
                out += line.substr(i + 1, close - i - 1);
                i = end;
                continue;
            }
        }
        out += line[i];
    }
    return out;
}

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos) {
            out.push_back(text.substr(start));
            break;
        }
        out.push_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    return out;
}

} // namespace

std::optional<ErrorEntry> error_entry(std::string_view manual, std::string_view code) {
    const std::vector<std::string_view> lines = lines_of(manual);
    const std::string heading = "### " + std::string(code) + ": ";
    std::size_t i = 0;
    while (i < lines.size() && !lines[i].starts_with(heading)) {
        ++i;
    }
    if (i == lines.size()) {
        return std::nullopt;
    }
    ErrorEntry e;
    e.code = std::string(code);
    e.title = plain(lines[i].substr(heading.size()));
    bool in_example = false;
    std::vector<std::string> body;
    for (++i; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        if (!in_example && l.starts_with("#")) {
            break; // the next entry or section
        }
        if (l.starts_with("```")) {
            in_example = !in_example;
            continue;
        }
        body.push_back(in_example ? "    " + std::string(l) : plain(l));
    }
    while (!body.empty() && body.front().empty()) {
        body.erase(body.begin());
    }
    while (!body.empty() && body.back().empty()) {
        body.pop_back();
    }
    for (const std::string& b : body) {
        e.text += b + "\n";
    }
    return e;
}

} // namespace keel::driver
