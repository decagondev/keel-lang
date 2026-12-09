// Human output (keel-diagnostics(5) "HUMAN FORMAT"). Layout is covered by golden files in
// tests/smoke/diag/golden/; it is for people, not a stable contract.
#include "keel/diag.h"

#include "text.h"

#include <algorithm>
#include <map>

namespace keel {
namespace {

struct Style {
    bool on;
    [[nodiscard]] std::string wrap(std::string_view code, std::string_view text) const {
        return on ? "\x1b[" + std::string(code) + "m" + std::string(text) + "\x1b[0m"
                  : std::string(text);
    }
    [[nodiscard]] std::string severity(Severity s, std::string_view text) const {
        switch (s) {
        case Severity::Error:
            return wrap("1;31", text);
        case Severity::Warning:
            return wrap("1;33", text);
        case Severity::Note:
            return wrap("1;36", text);
        }
        KEEL_UNREACHABLE("invalid Severity");
    }
    [[nodiscard]] std::string gutter(std::string_view text) const { return wrap("1;34", text); }
    [[nodiscard]] std::string bold(std::string_view text) const { return wrap("1", text); }
};

// One underline on a source line: `primary` uses ^, labels use -.
struct Mark {
    Span span;
    std::string text;
    bool primary;
};

std::string one_line(std::string s) {
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    return s;
}

std::string plural(std::size_t n, std::string_view word) {
    return std::to_string(n) + " " + std::string(word) + (n == 1 ? "" : "s");
}

class Writer {
  public:
    Writer(const SourceMap& sm, Style style) : sm_(&sm), style_(style) {}

    std::string diagnostic(const Diagnostic& d) {
        out_.clear();
        severity_ = d.severity;
        const std::string head =
            std::string(severity_name(d.severity)) + "[" + std::string(code_name(d.code)) + "]";
        out_ += style_.severity(d.severity, head) + ": " +
                style_.bold(diag_text::printable(one_line(d.message))) + "\n";

        // Group marks by file: the primary's file first, then other files in order of appearance.
        std::vector<std::pair<FileId, std::vector<Mark>>> groups;
        auto add = [&](Mark m) {
            auto it = std::find_if(groups.begin(), groups.end(),
                                   [&](const auto& g) { return g.first == m.span.file; });
            if (it == groups.end()) {
                groups.push_back({m.span.file, {}});
                it = std::prev(groups.end());
            }
            it->second.push_back(std::move(m));
        };
        std::vector<Label> labels = d.labels;
        if (d.primary) {
            // The first label on exactly the primary span supplies the text under the ^^^.
            auto same = std::find_if(labels.begin(), labels.end(),
                                     [&](const Label& l) { return l.span == *d.primary; });
            std::string text;
            if (same != labels.end()) {
                text = same->text;
                labels.erase(same);
            }
            add({*d.primary, text, true});
        }
        for (const Label& l : labels) {
            add({l.span, l.text, false});
        }

        width_ = 1;
        for (const auto& [file, marks] : groups) {
            for (const Mark& m : marks) {
                width_ =
                    std::max(width_, std::to_string(sm_->line_col(file, m.span.lo).line).size());
            }
        }
        for (const auto& [file, marks] : groups) {
            snippet(file, marks);
        }
        const std::string pad(width_ + 1, ' ');
        for (const std::string& n : d.notes) {
            out_ += pad + style_.bold("= note:") + " " + diag_text::printable(n) + "\n";
        }
        if (!d.counterexample.empty()) {
            out_ += pad + style_.bold("= counterexample:") + " ";
            for (std::size_t i = 0; i < d.counterexample.size(); ++i) {
                out_ += (i == 0 ? "" : ", ") + diag_text::printable(d.counterexample[i].first) +
                        " = " + diag_text::printable(d.counterexample[i].second);
            }
            out_ += "\n";
        }
        if (d.help) {
            out_ += pad + style_.bold("= help:") + " " + diag_text::printable(*d.help) + "\n";
        }
        return out_;
    }

  private:
    void snippet(FileId file, std::vector<Mark> marks) {
        std::stable_sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) {
            return a.span.lo < b.span.lo || (a.span.lo == b.span.lo && a.primary && !b.primary);
        });
        // The --> line points at the primary span if it is in this file, else at the first label.
        const auto primary =
            std::find_if(marks.begin(), marks.end(), [](const Mark& m) { return m.primary; });
        const LineCol at =
            sm_->line_col(file, (primary != marks.end() ? *primary : marks.front()).span.lo);
        const std::string pad(width_, ' ');
        out_ += pad + style_.gutter("-->") + " " + diag_text::printable(sm_->path(file)) + ":" +
                std::to_string(at.line) + ":" + std::to_string(at.col) + "\n";
        out_ += pad + " " + style_.gutter("|") + "\n";

        std::map<std::uint32_t, std::vector<const Mark*>> by_line;
        for (const Mark& m : marks) {
            by_line[sm_->line_col(file, m.span.lo).line].push_back(&m);
        }
        std::uint32_t previous = 0;
        for (const auto& [line, on_line] : by_line) {
            if (previous != 0 && line > previous + 1) {
                out_ += style_.gutter("...") + "\n";
            }
            previous = line;
            const std::string_view text = sm_->line_text(file, line);
            std::string number = std::to_string(line);
            number.insert(0, width_ - number.size(), ' ');
            out_ += style_.gutter(number + " |") + " " +
                    diag_text::printable(diag_text::expand_tabs(text)) + "\n";
            const std::uint32_t line_start = *sm_->offset(file, {line, 1});
            for (const Mark* m : on_line) {
                underline(file, *m, text, line_start);
            }
        }
    }

    void underline(FileId file, const Mark& m, std::string_view text, std::uint32_t line_start) {
        const std::uint32_t end_line = sm_->line_col(file, m.span.hi).line;
        const std::uint32_t start_line = sm_->line_col(file, m.span.lo).line;
        // Clamp: a span may start on the line ending (\n, or the \r that line_text() drops).
        const std::size_t lo = std::min<std::size_t>(m.span.lo - line_start, text.size());
        const std::size_t hi =
            end_line == start_line
                ? std::clamp<std::size_t>(m.span.hi - line_start, lo, text.size())
                : text.size();
        const std::size_t indent = diag_text::display_width(text.substr(0, lo));
        const std::size_t len =
            std::max<std::size_t>(1, diag_text::display_width(text.substr(lo, hi - lo)));
        std::string label = diag_text::printable(m.text);
        if (end_line != start_line) {
            label += (label.empty() ? "" : " ") + std::string("(continues to line ") +
                     std::to_string(end_line) + ")";
        }
        const std::string marks(len, m.primary ? '^' : '-');
        out_ += std::string(width_ + 1, ' ') + style_.gutter("|") + " " + std::string(indent, ' ') +
                (m.primary ? style_.severity(severity_, marks) : style_.gutter(marks)) +
                (label.empty() ? "" : " " + label) + "\n";
    }

    const SourceMap* sm_;
    Severity severity_ = Severity::Error; // colour of ^^^ for the diagnostic being written
    Style style_;
    std::size_t width_ = 1;
    std::string out_;
};

} // namespace

std::string HumanRenderer::render(std::span<const Diagnostic> diagnostics,
                                  const SourceMap& sources) const {
    if (diagnostics.empty()) {
        return {};
    }
    const Style style{options_.color};
    Writer writer(sources, style);
    std::string out;
    for (const Diagnostic& d : diagnostics) {
        out += writer.diagnostic(d) + "\n";
    }
    const SeverityCounts n = count_severities(diagnostics);
    std::string summary;
    for (const auto& [count, word] :
         {std::pair{n.errors, "error"}, {n.warnings, "warning"}, {n.notes, "note"}}) {
        if (count != 0) {
            summary += (summary.empty() ? "" : ", ") + plural(count, word);
        }
    }
    Severity worst = Severity::Note;
    if (n.errors != 0) {
        worst = Severity::Error;
    } else if (n.warnings != 0) {
        worst = Severity::Warning;
    }
    return out + style.severity(worst, summary) + "\n";
}

} // namespace keel
