// keel/cgen.h: the public interface of keel_cgen, and the only header other libraries may include.
// Responsibility: C11 backend: exec HIR to readable C, with #line directives back to the source.
// Design: docs/architecture/09-codegen.md · Implemented by: KEEL-053
#pragma once

#include "keel/hir.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace keel::cgen {

struct Options {
    std::string module;      // the module's name in mangled C names: `keel_<module>_<fn>`
    std::string source_path; // what #line directives name: the .kl file as given
    bool paranoid = false;   // keel-build(1) PARANOID: run-time checks of what was proven
    // keel test (KEEL-060): the program is a harness that runs the test blocks whose names
    // contain this filter, in place of `fn main()`. Unset for keel build and keel run.
    std::optional<std::string> tests;
    bool freestanding = false; // keel-build(1) TARGETS: no main, io or heap; keel_panic_hook
};

struct Output {
    std::string c;                     // one translation unit; it includes keel_rt.h
    bool has_main = false;             // a `fn main()` (no parameters, returns ()) exists
    std::vector<std::string> problems; // constructs the backend cannot emit: an internal error,
                                       // since only proven W1 programs reach it
    // What a freestanding program uses that needs an operating system (C0003): what, and where
    std::vector<std::pair<std::string, std::optional<Span>>> hosted_only;
};

// C11 for an erased module (keel::erase): every exec function, mangled, in source order, with
// forward declarations first. If there is a `fn main()`, `keel_program_main` calls it.
// No undefined behaviour (section 3): what C leaves undefined is proven absent or done in
// unsigned arithmetic.
[[nodiscard]] Output emit_c(const hir::Module& module, const Interner& names,
                            const SourceMap& sources, const Options& options);

// The runtime shim (rt/keel_rt.h and rt/keel_rt.c), embedded in the compiler at build time so
// `keel build` needs no install path.
[[nodiscard]] std::string_view runtime_header() noexcept;
[[nodiscard]] std::string_view runtime_source() noexcept;
// keel_rt_free.c: the freestanding runtime (keel-build(1) TARGETS, KEEL-084).
[[nodiscard]] std::string_view runtime_freestanding_source() noexcept;

// A C identifier for a Keel name: letters, digits and `_` kept, anything else `_`.
[[nodiscard]] std::string c_identifier(std::string_view name);

} // namespace keel::cgen
