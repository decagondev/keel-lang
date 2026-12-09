// keel guide and the AGENTS.md template, from keel-agents(7) (KEEL-105).
#include "guide.h"

#include <vector>

namespace keel::driver {

namespace {

std::vector<std::string_view> lines_of(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t at = 0;
    while (at < s.size()) {
        const std::size_t nl = s.find('\n', at);
        const std::size_t end = nl == std::string_view::npos ? s.size() : nl;
        out.push_back(s.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

std::string trimmed(const std::vector<std::string_view>& lines) {
    std::size_t a = 0;
    std::size_t b = lines.size();
    while (a < b && lines[a].empty()) {
        ++a;
    }
    while (b > a && lines[b - 1].empty()) {
        --b;
    }
    std::string out;
    for (std::size_t i = a; i < b; ++i) {
        out += std::string(lines[i]) + "\n";
    }
    return out;
}

} // namespace

std::string guide_text(std::string_view page) {
    std::vector<std::string_view> kept;
    bool started = false;
    for (const std::string_view line : lines_of(page)) {
        started = started || line.starts_with("# ");
        if (started && !line.starts_with("<!-- test:")) {
            kept.push_back(line);
        }
    }
    return trimmed(kept);
}

std::string guide_section(std::string_view page, std::string_view title) {
    std::vector<std::string_view> body;
    bool in = false;
    bool fenced = false; // a `## ` inside a code block is no heading
    for (const std::string_view line : lines_of(page)) {
        if (line.starts_with("```")) {
            fenced = !fenced;
        }
        if (!fenced && line.starts_with("## ")) {
            if (in) {
                break;
            }
            in = line.substr(3) == title;
            continue;
        }
        if (in) {
            body.push_back(line);
        }
    }
    return trimmed(body);
}

std::string agents_md(std::string_view page, std::string_view name) {
    return "# AGENTS.md: rules for AI agents working on `" + std::string(name) +
           "`\n\n"
           "This package is written in Keel, whose compiler proves that every function meets its "
           "contract. Run `keel guide` for the whole guide (keel-agents(7)): the commands, how to "
           "read keel's JSON, how to fix each proof failure, and a syntax cheat sheet.\n\n"
           "## The loop\n\n" +
           guide_section(page, "THE LOOP") + "\n## Rules\n\n" + guide_section(page, "RULES");
}

} // namespace keel::driver
