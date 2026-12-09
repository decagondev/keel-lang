// Laws DIAG-004 (every JSON line is valid UTF-8 JSON, one line per record, whatever bytes are in
// any field) and DIAG-006 (human output contains no control characters except newline and tab).
// Input layout: fields separated by NUL bytes: path, source, message, label, note, help, cex value.
#include "keel/diag.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace {
std::vector<std::string> split(std::string_view s) {
    std::vector<std::string> out(1);
    for (const char c : s) {
        if (c == '\0') {
            out.emplace_back();
        } else {
            out.back() += c;
        }
    }
    out.resize(7);
    return out;
}
} // namespace

// NOLINTNEXTLINE(readability-identifier-naming): name fixed by the libFuzzer ABI
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto f = split(std::string(data, data + size));
    keel::SourceMap sm;
    const keel::FileId file = sm.add(f[0], f[1]);
    const auto n = static_cast<std::uint32_t>(f[1].size());
    const keel::Span whole{file, 0, n};
    const keel::Span mid{file, n / 3, n - n / 3};
    const auto codes = keel::all_codes();
    std::vector<keel::Diagnostic> ds;
    ds.push_back(keel::Diagnostic(codes[size % codes.size()], whole, f[2])
                     .with_label(mid, f[3])
                     .with_note(f[4])
                     .with_help(f[5])
                     .with_counterexample(f[3], f[6]));
    ds.emplace_back(keel::Code::D0003, std::nullopt, f[5]);

    std::istringstream json(keel::JsonRenderer(f[4]).render(ds, sm));
    std::size_t lines = 0;
    for (std::string line; std::getline(json, line); ++lines) {
        if (!nlohmann::json::accept(line)) {
            std::abort(); // DIAG-004: not valid UTF-8 JSON
        }
    }
    if (lines != ds.size() + 2) {
        std::abort(); // DIAG-004: a record spilled onto extra lines
    }
    for (const char c : keel::HumanRenderer({.color = false}).render(ds, sm)) {
        const auto u = static_cast<unsigned char>(c);
        if ((u < 0x20U && c != '\n' && c != '\t') || u == 0x7FU) {
            std::abort(); // DIAG-006: a control character reached the terminal
        }
    }
    return 0;
}
