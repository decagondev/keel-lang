// The standard library's Keel modules, embedded in the compiler (KEEL-096): each one's module name
// (`std.spec`), its path as diagnostics show it (`std/spec.kl`) and its text.
#pragma once

#include <span>
#include <string_view>

namespace keel::driver {

struct StdSource {
    std::string_view module;
    std::string_view path;
    std::string_view text;
};

[[nodiscard]] std::span<const StdSource> std_sources() noexcept;

} // namespace keel::driver
