// build.h: private to keel_driver. Writing the C, driving the C compiler, running the program.
#pragma once

#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace keel::driver {

struct BuildRequest {
    std::filesystem::path build_dir; // .keel/build
    std::string name;                // the program's name: the file's stem
    std::string c_source;            // the generated translation unit
    std::filesystem::path output;    // -o, or empty for build_dir/name
    bool release = false;            // -O2 instead of -O1
    bool emit_c_only = false;        // --emit c
    std::optional<std::string> cc;   // keel.toml build.cc: before $CC
    std::optional<int> opt;          // keel.toml build.opt: -O<opt> for every build
    std::string target = "native";   // keel-build(1) TARGETS
    std::optional<std::filesystem::path> linker_script; // freestanding: link an .elf with it
    std::optional<std::filesystem::path> boot;          // freestanding: assembly linked first
};

[[nodiscard]] inline bool freestanding(std::string_view target) {
    return target != "native";
}

struct BuildResult {
    bool ok = false;
    std::string error; // could not write the files (an invocation or project problem)
    std::filesystem::path binary;
    std::string cc_command;
    int cc_status = 0;
    std::string cc_output; // what the C compiler printed (stdout and stderr)
};

// The C compiler command: $CC (which may hold options), or `cc`.
[[nodiscard]] std::string c_compiler();

[[nodiscard]] BuildResult build_program(const BuildRequest& request);

// Runs `binary` with `args`; its stdout is copied to `out`, its stderr and stdin are its own.
// Returns its exit status, 128 + n for a death by signal n.
[[nodiscard]] int run_program(const std::filesystem::path& binary,
                              const std::vector<std::string_view>& args, std::ostream& out);

} // namespace keel::driver
