// Includes its own public header first, which proves the header is self-contained.
#include "keel/support.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace keel {

namespace {
std::atomic<AssertionHandler> handler{nullptr}; // NOLINT(*-avoid-non-const-global-variables)
} // namespace

AssertionHandler set_assertion_handler(AssertionHandler h) noexcept {
    return handler.exchange(h);
}

} // namespace keel

namespace keel::detail {

void assertion_failed(const char* file, int line, const char* expr, const char* msg) noexcept {
    if (const AssertionHandler h = handler.load(); h != nullptr) {
        h(file, line, expr, msg); // should not return
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): abort path; no allocation, no streams
    std::fprintf(stderr, "%s:%d: assertion failed: %s: %s\n", file, line, expr, msg);
    std::fflush(stderr);
    std::abort();
}

} // namespace keel::detail
