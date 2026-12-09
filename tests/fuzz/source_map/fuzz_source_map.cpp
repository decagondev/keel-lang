// TEMPLATE fuzz target (KEEL-009): to add a target, copy this directory, rename, and add one
// keel_add_fuzzer(...) line in tests/fuzz/CMakeLists.txt. Assert the component's laws; std::abort()
// on a violation so both libFuzzer and the replay test report it.
//
// Laws: SUP-003 (offset(line_col(o)) == o) and SUP-004 (line_col strictly increasing) on arbitrary
// bytes, which covers invalid UTF-8, CR/LF mixtures and stray continuation bytes.
#include "keel/support.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

// NOLINTNEXTLINE(readability-identifier-naming): name fixed by the libFuzzer ABI
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("fuzz.kl", std::string(data, data + size));
    const std::string_view text = sm.text(f);
    keel::LineCol previous{0, 0};
    for (std::uint32_t o = 0; o <= text.size(); ++o) {
        const bool line_start = o == 0 || text[o - 1] == '\n';
        if (!line_start && o < text.size() &&
            (static_cast<unsigned char>(text[o]) & 0xC0U) == 0x80U) {
            continue; // positions: line starts, then every non-continuation byte (SourceMap's rule)
        }
        const keel::LineCol at = sm.line_col(f, o);
        if (sm.offset(f, at) != o || !(previous < at)) {
            std::abort(); // SUP-003 or SUP-004 violated
        }
        previous = at;
    }
    return 0;
}
