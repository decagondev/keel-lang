// SARIF 2.1.0 output: keel-diagnostics(5) SARIF (KEEL-104), validated against the OASIS schema by
// tests/smoke/diag/check_sarif.py.
#include "keel/diag.h"

#include "text.h"

#include <algorithm>
#include <cctype>

namespace keel {

namespace {

constexpr std::string_view kSchema =
    "https://docs.oasis-open.org/sarif/sarif/v2.1.0/errata01/os/schemas/sarif-schema-2.1.0.json";

std::string str(std::string_view s) {
    return "\"" + diag_text::json_escape(diag_text::sanitize_utf8(s)) + "\"";
}

std::string text_object(std::string_view s) {
    return "{\"text\":" + str(s) + "}";
}

std::string level(Severity s) {
    switch (s) {
    case Severity::Error:
        return "\"error\"";
    case Severity::Warning:
        return "\"warning\"";
    case Severity::Note:
        return "\"note\"";
    }
    return "\"none\"";
}

// The message, then its notes, counterexample and help, one per line (the human format's order).
std::string message(const Diagnostic& d) {
    std::string m = d.message;
    std::replace_if(m.begin(), m.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    for (const std::string& n : d.notes) {
        m += "\nnote: " + n;
    }
    if (!d.counterexample.empty()) {
        m += "\ncounterexample:";
        for (std::size_t i = 0; i < d.counterexample.size(); ++i) {
            m += (i == 0 ? " " : ", ") + d.counterexample[i].first + " = " +
                 d.counterexample[i].second;
        }
    }
    if (d.help) {
        m += "\nhelp: " + *d.help;
    }
    return m;
}

std::string properties(const Diagnostic& d) {
    std::string out = "{\"notes\":[";
    for (std::size_t i = 0; i < d.notes.size(); ++i) {
        out += (i == 0 ? "" : ",") + str(d.notes[i]);
    }
    out += "]";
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
    return out + "}";
}

} // namespace

std::string uri_encode(std::string_view path) {
    static constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out;
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) != 0 || c == '-' || c == '.' || c == '_' || c == '~' || c == '/') {
            out += c;
        } else {
            out += '%';
            out += kHex[u >> 4U];
            out += kHex[u & 0xFU];
        }
    }
    return out;
}

std::string errors_anchor(Code code) {
    // Python-Markdown's toc slug, for ASCII: keep word characters, spaces and `-`; lower case;
    // runs of spaces and `-` become one `-`. Anything else (`:`, backticks, quotes) goes.
    const std::string heading = std::string(code_name(code)) + ": " + std::string(code_title(code));
    std::string kept;
    for (const char c : heading) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x80 && (std::isalnum(u) != 0 || c == '_' || c == '-' || std::isspace(u) != 0)) {
            kept += static_cast<char>(std::tolower(u));
        }
    }
    const std::size_t a = kept.find_first_not_of(" \t\n");
    const std::size_t b = kept.find_last_not_of(" \t\n");
    kept = a == std::string::npos ? "" : kept.substr(a, b - a + 1);
    std::string out;
    for (const char c : kept) {
        const bool sep = c == '-' || std::isspace(static_cast<unsigned char>(c)) != 0;
        if (!sep) {
            out += c;
        } else if (out.empty() || out.back() != '-') {
            out += '-';
        }
    }
    return out;
}

std::string SarifLog::location(const SourceMap& sm, const Span& s) const {
    const std::string_view path = sm.path(s.file);
    const SarifArtifact a =
        options_.locate ? options_.locate(path) : SarifArtifact{uri_encode(path), "SRCROOT"};
    const LineCol from = sm.line_col(s.file, s.lo);
    const LineCol to = sm.line_col(s.file, s.hi);
    std::string artifact = "{\"uri\":" + str(a.uri);
    if (!a.base_id.empty()) {
        artifact += ",\"uriBaseId\":" + str(a.base_id);
    }
    artifact += "}";
    return "{\"artifactLocation\":" + artifact + R"(,"region":{"startLine":)" +
           std::to_string(from.line) + ",\"startColumn\":" + std::to_string(from.col) +
           ",\"endLine\":" + std::to_string(to.line) + ",\"endColumn\":" + std::to_string(to.col) +
           "}}";
}

void SarifLog::add(std::span<const Diagnostic> diagnostics, const SourceMap& sources) {
    for (const Diagnostic& d : diagnostics) {
        auto rule = std::find(rules_.begin(), rules_.end(), d.code);
        if (rule == rules_.end()) {
            rules_.push_back(d.code);
            rule = rules_.end() - 1;
        }
        std::string r = "{\"ruleId\":" + str(code_name(d.code)) +
                        ",\"ruleIndex\":" + std::to_string(rule - rules_.begin()) +
                        ",\"level\":" + level(d.severity) +
                        ",\"message\":" + text_object(message(d));
        if (d.primary) {
            r += R"(,"locations":[{"physicalLocation":)" + location(sources, *d.primary) + "}]";
        }
        if (!d.labels.empty()) {
            r += ",\"relatedLocations\":[";
            for (std::size_t i = 0; i < d.labels.size(); ++i) {
                r += (i == 0 ? "" : ",") + std::string("{\"id\":") + std::to_string(i + 1) +
                     ",\"physicalLocation\":" + location(sources, d.labels[i].span) +
                     ",\"message\":" + text_object(d.labels[i].text) + "}";
            }
            r += "]";
        }
        results_.push_back(r + ",\"properties\":" + properties(d) + "}");
    }
}

std::string SarifLog::text() const {
    std::string rules;
    for (std::size_t i = 0; i < rules_.size(); ++i) {
        const Code c = rules_[i];
        rules += (i == 0 ? "" : ",") + std::string("{\"id\":") + str(code_name(c)) +
                 ",\"shortDescription\":" + text_object(code_title(c)) + ",\"helpUri\":" +
                 str(options_.docs_url + "manual/keel-errors.7.html#" + errors_anchor(c)) +
                 R"(,"defaultConfiguration":{"level":)" + level(default_severity(c)) + "}}";
    }
    std::string bases;
    if (!options_.root_uri.empty()) {
        bases += R"("SRCROOT":{"uri":)" + str(options_.root_uri) + "},";
    }
    bases += R"("KEELSTD":{"description":)" +
             text_object("keel's standard library, built into keel") + "}";
    std::string results;
    for (std::size_t i = 0; i < results_.size(); ++i) {
        results += (i == 0 ? "" : ",") + results_[i];
    }
    return "{\"$schema\":" + str(kSchema) + R"(,"version":"2.1.0","runs":[{"tool":{"driver":{)" +
           R"("name":"keel","version":)" + str(options_.tool_version) +
           ",\"semanticVersion\":" + str(options_.tool_version) +
           ",\"informationUri\":" + str(options_.docs_url) + ",\"rules\":[" + rules +
           "]}},\"originalUriBaseIds\":{" + bases +
           R"(},"columnKind":"unicodeCodePoints","results":[)" + results + "]}]}\n";
}

std::string SarifRenderer::render(std::span<const Diagnostic> diagnostics,
                                  const SourceMap& sources) const {
    SarifLog log(options_);
    log.add(diagnostics, sources);
    return log.text();
}

} // namespace keel
