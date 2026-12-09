// LEX-003 (totality: no crash, no hang, no sanitizer report) plus LEX-001 and LEX-002 on arbitrary
// bytes, checked by the independent oracle in tests/harness/lex_oracle.h.
#include "keel/lex.h"
#include "lex_oracle.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

// NOLINTNEXTLINE(readability-identifier-naming): name fixed by the libFuzzer ABI
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string src(data, data + size);
    keel::SourceMap sm;
    const keel::FileId f = sm.add("fuzz.kl", src);
    keel::Interner names;
    keel::CollectingSink sink;
    const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
    if (const std::string problem = lex_oracle::check(src, tokens, names, sink.reported());
        !problem.empty()) {
        std::cerr << problem << '\n';
        std::abort();
    }
    return 0;
}
