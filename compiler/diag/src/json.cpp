// JSON lines output: the contract in keel-diagnostics(5) and manual/keel-diagnostics.schema.json.
#include "keel/diag.h"

#include "text.h"

#include <algorithm>

namespace keel {
namespace {

std::string str(std::string_view s) {
    return "\"" + diag_text::json_escape(diag_text::sanitize_utf8(s)) + "\"";
}

std::string one_line(std::string s) {
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    return s;
}

std::string location(const SourceMap& sm, const Span& s) {
    const LineCol a = sm.line_col(s.file, s.lo);
    const LineCol b = sm.line_col(s.file, s.hi);
    return "\"file\":" + str(sm.path(s.file)) + ",\"line\":" + std::to_string(a.line) +
           ",\"col\":" + std::to_string(a.col) + ",\"end_line\":" + std::to_string(b.line) +
           ",\"end_col\":" + std::to_string(b.col);
}

template <class T, class F> std::string array(const std::vector<T>& items, F each) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += (i == 0 ? "" : ",") + each(items[i]);
    }
    return out + "]";
}

std::string line(const Diagnostic& d, const SourceMap& sm) {
    std::string out = "{\"code\":" + str(code_name(d.code)) +
                      ",\"severity\":" + str(severity_name(d.severity)) +
                      ",\"message\":" + str(one_line(d.message));
    if (d.primary) {
        out += "," + location(sm, *d.primary);
    }
    out += ",\"labels\":" + array(d.labels, [&](const Label& l) {
               return "{" + location(sm, l.span) + ",\"text\":" + str(l.text) + "}";
           });
    out += ",\"notes\":" + array(d.notes, [](const std::string& n) { return str(n); });
    if (d.help) {
        out += ",\"help\":" + str(*d.help);
    }
    if (!d.counterexample.empty()) {
        out += ",\"counterexample\":{";
        for (std::size_t i = 0; i < d.counterexample.size(); ++i) {
            out += (i == 0 ? "" : ",") + str(d.counterexample[i].first) + ":" +
                   str(d.counterexample[i].second);
        }
        out += "}";
    }
    return out + "}\n";
}

} // namespace

void JsonLog::add(std::span<const Diagnostic> diagnostics, const SourceMap& sources) {
    for (const Diagnostic& d : diagnostics) {
        lines_ += line(d, sources);
    }
    const SeverityCounts n = count_severities(diagnostics);
    counts_.errors += n.errors;
    counts_.warnings += n.warnings;
    counts_.notes += n.notes;
}

std::string JsonLog::text() const {
    return "{\"schema\":" + std::to_string(kDiagSchemaVersion) + ",\"keel\":" + str(version_) +
           "}\n" + lines_ + R"({"summary":{"errors":)" + std::to_string(counts_.errors) +
           R"(,"warnings":)" + std::to_string(counts_.warnings) + R"(,"notes":)" +
           std::to_string(counts_.notes) + "}}\n";
}

std::string JsonRenderer::render(std::span<const Diagnostic> diagnostics,
                                 const SourceMap& sources) const {
    JsonLog log(version_);
    log.add(diagnostics, sources);
    return log.text();
}

} // namespace keel
