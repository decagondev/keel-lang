// Includes its own public header first, which proves the header is self-contained.
#include "keel/diag.h"

#include <algorithm>
#include <array>

namespace keel {
namespace {

struct CodeInfo {
    Code code;
    std::string_view name;
    Severity severity;
    std::string_view title;
};

// NOLINTBEGIN(cppcoreguidelines-macro-usage): expands the one code table in keel/diag.h
constexpr std::array kCodes = {
#define KEEL_DIAG_INFO(code, severity, title)                                                      \
    CodeInfo{Code::code, #code, Severity::severity, title},
    KEEL_DIAG_CODES(KEEL_DIAG_INFO)
#undef KEEL_DIAG_INFO
};
// NOLINTEND(cppcoreguidelines-macro-usage)

// info() indexes kCodes by enum value; prove at compile time that entry i is code i.
static_assert([] {
    std::size_t i = 0;
    for (const CodeInfo& c : kCodes) {
        if (static_cast<std::size_t>(c.code) != i++) {
            return false;
        }
    }
    return true;
}());

constexpr auto kAllCodes = [] {
    std::array<Code, kCodes.size()> out{};
    std::transform(kCodes.begin(), kCodes.end(), out.begin(),
                   [](const CodeInfo& c) { return c.code; });
    return out;
}();

const CodeInfo& info(Code code) noexcept {
    const auto i = static_cast<std::size_t>(code);
    KEEL_ASSERT(i < kCodes.size(), "invalid Code");
    return kCodes[i]; // NOLINT(cppcoreguidelines-pro-bounds-constant-array-index): checked above
}

std::strong_ordering compare_spans(const Span& a, const Span& b) {
    if (auto c = a.file <=> b.file; c != 0) {
        return c;
    }
    if (auto c = a.lo <=> b.lo; c != 0) {
        return c;
    }
    return a.hi <=> b.hi;
}

} // namespace

std::string_view severity_name(Severity severity) noexcept {
    switch (severity) {
    case Severity::Error:
        return "error";
    case Severity::Warning:
        return "warning";
    case Severity::Note:
        return "note";
    }
    KEEL_UNREACHABLE("invalid Severity");
}

std::string_view code_name(Code code) noexcept {
    return info(code).name;
}
std::string_view code_title(Code code) noexcept {
    return info(code).title;
}
Severity default_severity(Code code) noexcept {
    return info(code).severity;
}
std::span<const Code> all_codes() noexcept {
    return kAllCodes;
}

std::optional<Code> code_from_name(std::string_view name) noexcept {
    const auto* it = std::find_if(kCodes.begin(), kCodes.end(),
                                  [&](const CodeInfo& c) { return c.name == name; });
    return it == kCodes.end() ? std::nullopt : std::optional<Code>(it->code);
}

Diagnostic::Diagnostic(Code what, std::optional<Span> where, std::string text)
    : code(what), severity(default_severity(what)), primary(where), message(std::move(text)) {}

Diagnostic& Diagnostic::with_label(Span span, std::string text) {
    labels.push_back({span, std::move(text)});
    return *this;
}
Diagnostic& Diagnostic::with_note(std::string text) {
    notes.push_back(std::move(text));
    return *this;
}
Diagnostic& Diagnostic::with_help(std::string text) {
    help = std::move(text);
    return *this;
}
Diagnostic& Diagnostic::with_counterexample(std::string variable, std::string value) {
    counterexample.emplace_back(std::move(variable), std::move(value));
    return *this;
}

std::strong_ordering compare(const Diagnostic& a, const Diagnostic& b) {
    if (auto c =
            static_cast<int>(a.primary.has_value()) <=> static_cast<int>(b.primary.has_value());
        c != 0) {
        return c; // unlocated first
    }
    if (a.primary && b.primary) {
        if (auto c = compare_spans(*a.primary, *b.primary); c != 0) {
            return c;
        }
    }
    if (auto c = code_name(a.code) <=> code_name(b.code); c != 0) {
        return c;
    }
    if (auto c = a.severity <=> b.severity; c != 0) {
        return c;
    }
    if (auto c = a.message <=> b.message; c != 0) {
        return c;
    }
    const auto label_cmp = [](const Label& x, const Label& y) {
        if (auto c = compare_spans(x.span, y.span); c != 0) {
            return c;
        }
        return x.text <=> y.text;
    };
    if (auto c = std::lexicographical_compare_three_way(
            a.labels.begin(), a.labels.end(), b.labels.begin(), b.labels.end(), label_cmp);
        c != 0) {
        return c;
    }
    if (auto c = a.notes <=> b.notes; c != 0) {
        return c;
    }
    if (auto c = a.help <=> b.help; c != 0) {
        return c;
    }
    return a.counterexample <=> b.counterexample;
}

SeverityCounts count_severities(std::span<const Diagnostic> diagnostics) noexcept {
    SeverityCounts n;
    for (const Diagnostic& d : diagnostics) {
        switch (d.severity) {
        case Severity::Error:
            ++n.errors;
            break;
        case Severity::Warning:
            ++n.warnings;
            break;
        case Severity::Note:
            ++n.notes;
            break;
        }
    }
    return n;
}

void CollectingSink::report(Diagnostic diagnostic) {
    reported_.push_back(std::move(diagnostic));
}

std::size_t CollectingSink::count(Severity severity) const {
    return static_cast<std::size_t>(
        std::count_if(reported_.begin(), reported_.end(),
                      [&](const Diagnostic& d) { return d.severity == severity; }));
}

std::vector<Diagnostic> CollectingSink::sorted() const {
    std::vector<Diagnostic> out = reported_;
    std::sort(out.begin(), out.end(), diagnostic_less);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} // namespace keel
