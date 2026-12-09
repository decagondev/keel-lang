// keel.toml (keel.toml(5), KEEL-055): the TOML subset keel reads, checked against the keys it
// defines. Internal to the driver.
#pragma once

#include "keel/diag.h"
#include "keel/support.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace keel::driver {

// What a valid keel.toml says. Unset optionals take the defaults of keel.toml(5) KEYS.
struct Manifest {
    std::string name;    // package.name
    std::string version; // package.version
    std::string target = "native";
    std::optional<std::string> cc;            // build.cc
    std::optional<int> opt;                   // build.opt, 0..3
    std::optional<std::string> linker_script; // build.linker_script: freestanding, as written
    std::optional<std::string> boot;          // build.boot: assembly linked first; needs a script
    std::optional<std::uint32_t> timeout_ms;  // proof.timeout_ms, >= 1
    std::optional<std::uint32_t> jobs;        // proof.jobs, 0 = one per core
    std::string solver = "z3";                // proof.solver: z3, or cvc5 when built with it
};

// Reads `text`, the keel.toml registered as `file`, reporting D0001 and D0002 into `sink` at their
// places. `keel_version` is this keel's `MAJOR.MINOR.PATCH`, for `package.keel`. Returns the
// manifest only when nothing was reported.
[[nodiscard]] std::optional<Manifest> read_manifest(std::string_view text, FileId file,
                                                    DiagSink& sink, std::string_view keel_version);

// keel-new(1): the keel.toml it writes, which read_manifest accepts (KEEL-055 law NEW-001).
[[nodiscard]] std::string new_manifest(std::string_view name, std::string_view keel_version,
                                       std::string_view target = "native");

// keel.toml(5) package.name: a letter, then letters, digits, `_` and `-`.
[[nodiscard]] bool valid_package_name(std::string_view name);

} // namespace keel::driver
