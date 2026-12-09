// Fixture for diagnostics smoke tests. Modes:
//   codes            the code table as "CODE<TAB>severity<TAB>title" lines (DIAG-003)
//   human | color    the fixture set rendered for humans, plain or coloured (golden files)
//   json             the fixture set as JSON lines (golden file + schema validation)
//   random <seed> <n>  n pseudo-random diagnostics with arbitrary bytes, as JSON lines (schema)
//   sarif            the fixture set as a SARIF log (golden file + OASIS schema, KEEL-104)
//   sarif-random <seed> <n>  the random set as a SARIF log (schema)
//   sarif-codes      one diagnostic of every code as a SARIF log: every rule's helpUri
#include "keel/diag.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using keel::Code;
using keel::Diagnostic;
using keel::Span;

namespace {

// Covers: tab alignment, UTF-8 columns, multi-line span, secondary labels in the same and another
// file, empty span at end of line, unlocated diagnostic, notes/help/counterexample, every severity,
// and a duplicate plus scrambled report order (sorting and dedup).
std::vector<Diagnostic> fixture(keel::SourceMap& sm) {
    const keel::FileId ring = sm.add("src/ring.kl", "pub struct Ring {\n"
                                                    "\tbuf: [u32; 64]\n"
                                                    "    head: u32\n"
                                                    "}\n"
                                                    "\n"
                                                    "fn push(r: &mut Ring, x: u32) {\n"
                                                    "    r.buf[(r.head + r.len) % 64] = x\n"
                                                    "}\n");
    const keel::FileId cafe = sm.add("src/café.kl", "let café = \"⟂\"\nlet s = \"open\n");
    auto at = [&](keel::FileId f, std::uint32_t line, std::uint32_t col, std::uint32_t len) {
        const std::uint32_t lo = *sm.offset(f, {line, col});
        return Span{f, lo, lo + len};
    };
    const Span sum = at(ring, 7, 12, 14); // r.head + r.len
    std::vector<Diagnostic> ds;
    ds.push_back(Diagnostic(Code::V0003, sum, "arithmetic overflow possible")
                     .with_label(sum, "u32 addition may exceed u32.MAX")
                     .with_label(at(ring, 3, 5, 4), "`head` has no upper bound")
                     .with_counterexample("r.head", "4294967295")
                     .with_counterexample("r.len", "1")
                     .with_help("add `invariant head < 64` to struct Ring"));
    ds.push_back(Diagnostic(Code::W0001, at(cafe, 1, 5, 5),
                            "unused variable `café`") // 4 characters, 5 bytes
                     .with_label(at(cafe, 1, 5, 5), "never read")
                     .with_help("remove it or rename it to `_café`"));
    ds.push_back(Diagnostic(Code::D0003, std::nullopt, "no keel.toml found")
                     .with_help("run `keel new` or pass a file"));
    const std::uint32_t body_lo = *sm.offset(ring, {6, 31});
    const std::uint32_t body_hi = *sm.offset(ring, {8, 2});
    ds.push_back(
        Diagnostic(Code::T0001, Span{ring, body_lo, body_hi}, "function body has type `()`")
            .with_label(Span{ring, body_lo, body_hi}, "expected `bool`")
            .with_label(at(cafe, 1, 1, 3), "declared elsewhere")
            .with_note("`push` is declared to return `bool`"));
    const std::uint32_t eol = *sm.offset(cafe, {2, 14});
    ds.push_back(
        Diagnostic(Code::L0002, Span{cafe, eol, eol}, "unterminated string")
            .with_label(Span{cafe, eol, eol}, "string starts at column 9 and is never closed"));
    ds.push_back(Diagnostic(Code::N0001, at(ring, 2, 8, 3), "unknown name `u32`")
                     .with_label(at(ring, 2, 8, 3), "not found in this scope"));
    ds.push_back(
        Diagnostic(Code::W0100, at(ring, 6, 4, 4), "proof of `push` was flaky across seeds"));
    ds.back().severity = keel::Severity::Note;
    ds.push_back(ds.front()); // exact duplicate: must print once
    return ds;
}

std::uint64_t next(std::uint64_t& s) {
    return s = s * 6364136223846793005ULL + 1442695040888963407ULL;
}

std::string random_bytes(std::uint64_t& s) {
    std::string out(static_cast<std::size_t>(next(s) >> 60U), '\0');
    for (char& c : out) {
        c = static_cast<char>(next(s) >> 56U);
    }
    return out;
}

std::vector<Diagnostic> random_set(keel::SourceMap& sm, std::uint64_t seed, int n) {
    const keel::FileId f = sm.add(random_bytes(seed), random_bytes(seed) + random_bytes(seed));
    const auto size = static_cast<std::uint32_t>(sm.text(f).size());
    const auto codes = keel::all_codes();
    std::vector<Diagnostic> ds;
    for (int i = 0; i < n; ++i) {
        const auto lo = static_cast<std::uint32_t>(next(seed) % (size + 1));
        const auto hi = lo + static_cast<std::uint32_t>(next(seed) % (size - lo + 1));
        std::optional<Span> where;
        if (next(seed) % 4 != 0) {
            where = Span{f, lo, hi};
        }
        Diagnostic d(codes[next(seed) % codes.size()], where, random_bytes(seed));
        d.with_label(Span{f, lo, hi}, random_bytes(seed))
            .with_note(random_bytes(seed))
            .with_help(random_bytes(seed));
        d.with_counterexample(random_bytes(seed), random_bytes(seed));
        ds.push_back(std::move(d));
    }
    return ds;
}

std::vector<Diagnostic> sorted(std::vector<Diagnostic> ds) {
    keel::CollectingSink sink;
    for (auto& d : ds) {
        sink.report(std::move(d));
    }
    return sink.sorted();
}

keel::SarifOptions sarif_options() {
    return {.tool_version = "0.0.0",
            .docs_url = "https://keel-lang.vortixwave.com/",
            .root_uri = "file:///home/me/ring/",
            .locate = {}};
}

} // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    keel::SourceMap sm;
    std::string out;
    if (mode == "codes") {
        for (Code c : keel::all_codes()) {
            out += std::string(keel::code_name(c)) + "\t" +
                   std::string(keel::severity_name(keel::default_severity(c))) + "\t" +
                   std::string(keel::code_title(c)) + "\n";
        }
    } else if (mode == "human" || mode == "color") {
        out = keel::HumanRenderer({.color = mode == "color"}).render(sorted(fixture(sm)), sm);
    } else if (mode == "json") {
        out = keel::JsonRenderer("0.0.0").render(sorted(fixture(sm)), sm);
    } else if (mode == "random" && argc == 4) {
        out = keel::JsonRenderer("0.0.0").render(
            sorted(random_set(sm, std::strtoull(argv[2], nullptr, 10), std::atoi(argv[3]))), sm);
    } else if (mode == "sarif") {
        out = keel::SarifRenderer(sarif_options()).render(sorted(fixture(sm)), sm);
    } else if (mode == "sarif-random" && argc == 4) {
        out = keel::SarifRenderer(sarif_options())
                  .render(sorted(random_set(sm, std::strtoull(argv[2], nullptr, 10),
                                            std::atoi(argv[3]))),
                          sm);
    } else if (mode == "sarif-codes") {
        std::vector<Diagnostic> ds;
        for (const Code c : keel::all_codes()) {
            ds.emplace_back(c, std::nullopt, std::string(keel::code_title(c)));
        }
        out = keel::SarifRenderer(sarif_options()).render(ds, sm);
    } else {
        std::fputs("usage: keel_diag_fixture codes|human|color|json|random <seed> <n>|sarif|"
                   "sarif-random <seed> <n>|sarif-codes\n",
                   stderr);
        return 2;
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
