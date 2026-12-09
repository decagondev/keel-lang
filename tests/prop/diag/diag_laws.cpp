// Laws DIAG-001, 002, 004, 005 (docs/architecture/01 §3). DIAG-003 is a smoke test (code table vs
// manual). nlohmann::json is an independent, strict parser: it rejects invalid UTF-8 and malformed
// JSON.
#include "keel/diag.h"
#include "law.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <vector>

namespace {

using nlohmann::json;

// Valid UTF-8 text from tricky pieces; `one_line` excludes line breaks (diagnostic messages).
rc::Gen<std::string> gen_text(bool one_line) {
    std::vector<std::string> pieces = {"a", "Z",  "_",    " ",    "\"",   "\\", "/", "\t", "é",
                                       "⟂", "😀", "\x01", "\x1b", "\x7f", "{",  "}", ","};
    if (!one_line) {
        pieces.insert(pieces.end(), {"\n", "\r\n"});
    }
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(pieces)),
                        [](const std::vector<std::string>& ps) {
                            std::string s;
                            for (const auto& p : ps) {
                                s += p;
                            }
                            return s;
                        });
}

rc::Gen<std::string> gen_bytes() {
    return rc::gen::arbitrary<std::string>();
}

struct World {
    keel::SourceMap sm;
    std::vector<keel::FileId> files;
};

World gen_world(bool valid_utf8) {
    World w;
    for (int i = 0; i < 2; ++i) {
        std::string path = valid_utf8 ? *gen_text(true) : *gen_bytes();
        std::string text = valid_utf8 ? *gen_text(false) : *gen_bytes();
        w.files.push_back(w.sm.add(std::move(path), std::move(text)));
    }
    return w;
}

keel::Span gen_span(const World& w) {
    const keel::FileId f = *rc::gen::elementOf(w.files);
    const auto size = static_cast<std::uint32_t>(w.sm.text(f).size());
    const auto lo = *rc::gen::inRange<std::uint32_t>(0, size + 1);
    const auto hi = *rc::gen::inRange<std::uint32_t>(lo, size + 1);
    return {f, lo, hi};
}

keel::Diagnostic gen_diag(const World& w, bool valid_utf8) {
    auto text = [&](bool one_line) { return valid_utf8 ? *gen_text(one_line) : *gen_bytes(); };
    const auto codes = keel::all_codes();
    std::optional<keel::Span> primary;
    if (*rc::gen::inRange(0, 5) != 0) {
        primary = gen_span(w);
    }
    keel::Diagnostic d(*rc::gen::elementOf(std::vector<keel::Code>(codes.begin(), codes.end())),
                       primary, text(true));
    d.severity =
        *rc::gen::element(keel::Severity::Error, keel::Severity::Warning, keel::Severity::Note);
    for (int i = *rc::gen::inRange(0, 3); i > 0; --i) {
        d.with_label(gen_span(w), text(false));
    }
    for (int i = *rc::gen::inRange(0, 3); i > 0; --i) {
        d.with_note(text(false));
    }
    if (*rc::gen::arbitrary<bool>()) {
        d.with_help(text(false));
    }
    for (int i = *rc::gen::inRange(0, 3); i > 0; --i) {
        d.with_counterexample("v" + std::to_string(i),
                              text(false)); // distinct, source-ordered keys
    }
    return d;
}

std::vector<std::string> lines_of(const std::string& out) {
    std::vector<std::string> lines;
    std::istringstream in(out);
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
    }
    return lines;
}

json location(const keel::SourceMap& sm, keel::Span s) {
    const auto a = sm.line_col(s.file, s.lo);
    const auto b = sm.line_col(s.file, s.hi);
    return {{"file", sm.path(s.file)},
            {"line", a.line},
            {"col", a.col},
            {"end_line", b.line},
            {"end_col", b.col}};
}

// What keel-diagnostics(5) says a diagnostic line must contain, built independently of the
// renderer.
json expected(const keel::Diagnostic& d, const keel::SourceMap& sm) {
    json j = {{"code", keel::code_name(d.code)},
              {"severity", keel::severity_name(d.severity)},
              {"message", d.message}};
    if (d.primary) {
        j.update(location(sm, *d.primary));
    }
    j["labels"] = json::array();
    for (const auto& l : d.labels) {
        json lj = location(sm, l.span);
        lj["text"] = l.text;
        j["labels"].push_back(lj);
    }
    j["notes"] = d.notes;
    if (d.help) {
        j["help"] = *d.help;
    }
    if (!d.counterexample.empty()) {
        j["counterexample"] = json::object();
        for (const auto& [k, v] : d.counterexample) {
            j["counterexample"][k] = v;
        }
    }
    return j;
}

} // namespace

LAW("DIAG-001", "JSON output parses back to the diagnostics that were rendered", [] {
    const World w = gen_world(true);
    std::vector<keel::Diagnostic> ds;
    for (int i = *rc::gen::inRange(0, 6); i > 0; --i) {
        ds.push_back(gen_diag(w, true));
    }
    const auto lines = lines_of(keel::JsonRenderer("t").render(ds, w.sm));
    RC_ASSERT(lines.size() == ds.size() + 2);
    RC_ASSERT(json::parse(lines.front()) == json({{"schema", 1}, {"keel", "t"}}));
    for (std::size_t i = 0; i < ds.size(); ++i) {
        RC_ASSERT(json::parse(lines[i + 1]) == expected(ds[i], w.sm));
    }
});

LAW("DIAG-002", "sorted() is independent of report order and drops exact duplicates", [] {
    const World w = gen_world(true);
    std::vector<keel::Diagnostic> ds;
    for (int i = *rc::gen::inRange(0, 8); i > 0; --i) {
        ds.push_back(gen_diag(w, true));
        if (*rc::gen::inRange(0, 4) == 0) {
            ds.push_back(ds.back()); // duplicate
        }
    }
    std::vector<keel::Diagnostic> shuffled = ds;
    for (std::size_t i = shuffled.size(); i > 1; --i) {
        std::swap(shuffled[i - 1], shuffled[*rc::gen::inRange<std::size_t>(0, i)]);
    }
    keel::CollectingSink a;
    keel::CollectingSink b;
    for (const auto& d : ds) {
        a.report(d);
    }
    for (const auto& d : shuffled) {
        b.report(d);
    }
    const auto out = a.sorted();
    RC_ASSERT(out == b.sorted());
    for (std::size_t i = 1; i < out.size(); ++i) {
        RC_ASSERT(keel::diagnostic_less(out[i - 1], out[i])); // strictly increasing: no duplicates
    }
    for (const auto& d : ds) {
        RC_ASSERT(std::find(out.begin(), out.end(), d) != out.end()); // nothing lost
    }
});

LAW("DIAG-004",
    "for any bytes in any field, every JSON line is valid UTF-8 JSON of the right shape", [] {
        const World w = gen_world(false);
        std::vector<keel::Diagnostic> ds;
        for (int i = *rc::gen::inRange(0, 4); i > 0; --i) {
            ds.push_back(gen_diag(w, false));
        }
        const auto lines = lines_of(keel::JsonRenderer("t").render(ds, w.sm));
        RC_ASSERT(lines.size() == ds.size() + 2); // nothing leaked a raw newline
        for (std::size_t i = 0; i < lines.size(); ++i) {
            RC_ASSERT(
                json::accept(lines[i])); // strict: rejects invalid UTF-8 and control characters
            const json j = json::parse(lines[i]);
            if (i > 0 && i + 1 < lines.size()) {
                for (const char* key : {"code", "severity", "message", "labels", "notes"}) {
                    RC_ASSERT(j.contains(key));
                }
                RC_ASSERT(j["message"].get<std::string>().find('\n') == std::string::npos);
            }
        }
    });

LAW("DIAG-005", "summary counts equal the diagnostics of each severity", [] {
    const World w = gen_world(true);
    std::vector<keel::Diagnostic> ds;
    for (int i = *rc::gen::inRange(0, 10); i > 0; --i) {
        ds.push_back(gen_diag(w, true));
    }
    const auto lines = lines_of(keel::JsonRenderer("t").render(ds, w.sm));
    const json summary = json::parse(lines.back())["summary"];
    auto count = [&](keel::Severity s) {
        return std::count_if(ds.begin(), ds.end(),
                             [s](const keel::Diagnostic& d) { return d.severity == s; });
    };
    RC_ASSERT(summary["errors"] == count(keel::Severity::Error));
    RC_ASSERT(summary["warnings"] == count(keel::Severity::Warning));
    RC_ASSERT(summary["notes"] == count(keel::Severity::Note));
});

// ---- SARIF (keel-diagnostics(5) SARIF, KEEL-104)

namespace {

json region(const keel::SourceMap& sm, keel::Span s) {
    const auto a = sm.line_col(s.file, s.lo);
    const auto b = sm.line_col(s.file, s.hi);
    return {
        {"startLine", a.line}, {"startColumn", a.col}, {"endLine", b.line}, {"endColumn", b.col}};
}

keel::SarifOptions sarif_options() {
    return {.tool_version = "t",
            .docs_url = "https://d.example/",
            .root_uri = "file:///r/",
            .locate = {}};
}

} // namespace

LAW("SARIF-001", "each SARIF result is its diagnostic: code, level, places, message parts", [] {
    const World w = gen_world(true);
    std::vector<keel::Diagnostic> ds;
    for (int i = *rc::gen::inRange(0, 6); i > 0; --i) {
        ds.push_back(gen_diag(w, true));
    }
    const json log = json::parse(keel::SarifRenderer(sarif_options()).render(ds, w.sm));
    RC_ASSERT(log["version"] == "2.1.0");
    RC_ASSERT(log["runs"].size() == 1U);
    const json& run = log["runs"][0];
    const json& rules = run["tool"]["driver"]["rules"];
    const json& results = run["results"];
    RC_ASSERT(results.size() == ds.size());
    std::vector<std::string> seen; // rules: each code once, in order of first use
    for (const keel::Diagnostic& d : ds) {
        const std::string code(keel::code_name(d.code));
        if (std::find(seen.begin(), seen.end(), code) == seen.end()) {
            seen.push_back(code);
        }
    }
    RC_ASSERT(rules.size() == seen.size());
    for (std::size_t i = 0; i < seen.size(); ++i) {
        RC_ASSERT(rules[i]["id"] == seen[i]);
    }
    for (std::size_t i = 0; i < ds.size(); ++i) {
        const keel::Diagnostic& d = ds[i];
        const json& r = results[i];
        RC_ASSERT(r["ruleId"] == keel::code_name(d.code));
        RC_ASSERT(rules[r["ruleIndex"].get<std::size_t>()]["id"] == r["ruleId"]);
        RC_ASSERT(r["level"] == keel::severity_name(d.severity));
        RC_ASSERT(r["message"]["text"].get<std::string>().starts_with(d.message));
        RC_ASSERT(r.contains("locations") == d.primary.has_value());
        if (d.primary) {
            RC_ASSERT(r["locations"][0]["physicalLocation"]["region"] == region(w.sm, *d.primary));
            RC_ASSERT(r["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] ==
                      keel::uri_encode(w.sm.path(d.primary->file)));
        }
        const std::size_t labels =
            r.contains("relatedLocations") ? r["relatedLocations"].size() : 0;
        RC_ASSERT(labels == d.labels.size());
        for (std::size_t k = 0; k < d.labels.size(); ++k) {
            const json& l = r["relatedLocations"][k];
            RC_ASSERT(l["id"] == k + 1);
            RC_ASSERT(l["message"]["text"] == d.labels[k].text);
            RC_ASSERT(l["physicalLocation"]["region"] == region(w.sm, d.labels[k].span));
        }
        RC_ASSERT(r["properties"]["notes"] == json(d.notes));
        RC_ASSERT(r["properties"].contains("help") == d.help.has_value());
        RC_ASSERT(r["properties"].contains("counterexample") == !d.counterexample.empty());
        for (const auto& [k, v] : d.counterexample) {
            RC_ASSERT(r["properties"]["counterexample"][k] == v);
        }
    }
});

LAW("SARIF-002", "for any bytes, a SARIF log is one valid UTF-8 JSON document, and batches add up",
    [] {
        const World w = gen_world(false);
        std::vector<keel::Diagnostic> ds;
        for (int i = *rc::gen::inRange(0, 6); i > 0; --i) {
            ds.push_back(gen_diag(w, false));
        }
        const std::string text = keel::SarifRenderer(sarif_options()).render(ds, w.sm);
        RC_ASSERT(text.ends_with("}\n"));
        RC_ASSERT(text.find('\n') == text.size() - 1); // one line
        const json log = json::parse(text);            // throws on invalid UTF-8 or JSON
        RC_ASSERT(log["runs"][0]["results"].size() == ds.size());
        const auto cut = *rc::gen::inRange<std::size_t>(0, ds.size() + 1);
        keel::SarifLog two(sarif_options()); // keel fmt: one batch per file
        two.add(std::span(ds).first(cut), w.sm);
        two.add(std::span(ds).subspan(cut), w.sm);
        RC_ASSERT(two.text() == text);
    });

LAW("DIAG-008", "JSON lines built from batches are one stream: one header, one summary", [] {
    const World w = gen_world(true);
    std::vector<keel::Diagnostic> ds;
    for (int i = *rc::gen::inRange(0, 8); i > 0; --i) {
        ds.push_back(gen_diag(w, true));
    }
    const std::string one = keel::JsonRenderer("t").render(ds, w.sm);
    keel::JsonLog log("t"); // keel fmt: one batch per file (BUG-0055)
    std::size_t at = 0;
    while (at < ds.size()) {
        const auto n = *rc::gen::inRange<std::size_t>(0, ds.size() - at + 1);
        log.add(std::span(ds).subspan(at, n), w.sm);
        at += n;
        if (n == 0) {
            log.add(std::span(ds).subspan(at), w.sm);
            at = ds.size();
        }
    }
    RC_ASSERT(log.text() == one);
});
