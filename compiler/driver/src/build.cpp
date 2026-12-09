// keel build and keel run (keel-build(1), keel-run(1), KEEL-054): writing the generated C and the
// runtime shim to .keel/build/c/, driving the C compiler, and running the program.
#include "build.h"

#include "keel/cgen.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/wait.h>

namespace keel::driver {

namespace {

// A word for `sh -c`: in single quotes, with each `'` closed, escaped and reopened.
std::string quote(std::string_view word) {
    std::string out = "'";
    for (const char c : word) {
        out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    }
    return out + "'";
}

bool write_file(const std::filesystem::path& p, std::string_view text) {
    std::ofstream out(p, std::ios::binary);
    out << text;
    return static_cast<bool>(out);
}

// Runs `command` with sh, its stdout (and stderr, if `merge`) captured in `output`. Returns the
// exit status as a shell reports it: 128 + n for a death by signal n.
int capture(const std::string& command, std::string& output, bool merge) {
    const std::string full = command + (merge ? " 2>&1" : "");
    // NOLINTNEXTLINE(cert-env33-c): the command is built from quoted words only
    FILE* pipe = popen(full.c_str(), "r");
    if (pipe == nullptr) {
        return 127;
    }
    std::array<char, 4096> buf{};
    std::size_t n = 0;
    while ((n = std::fread(buf.data(), 1, buf.size(), pipe)) > 0) {
        output.append(buf.data(), n);
    }
    const int status = pclose(pipe);
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return 127;
}

// keel-build(1) TARGETS: the compiler and the flags of a freestanding build.
std::string freestanding_command(const BuildRequest& r) {
    const bool riscv = r.target == "freestanding-riscv64";
    std::string cc;
    if (r.cc) {
        cc = *r.cc; // a riscv64 build.cc compiles for riscv64 itself
    } else {
        cc = riscv ? std::string("clang --target=riscv64-unknown-elf") : c_compiler();
    }
    std::string flags = riscv ? " -march=rv64gc -mabi=lp64d -mcmodel=medany"
                              : " -m64 -mno-red-zone -mgeneral-regs-only";
    flags += " -ffreestanding -fno-stack-protector -fno-pic";
    if (r.linker_script) {
        flags += " -nostdlib -static -no-pie -T " + quote(r.linker_script->string());
        if (riscv) {
            flags += " -fuse-ld=lld";
        }
    }
    return cc + flags;
}

} // namespace

std::string c_compiler() {
    const char* cc = std::getenv("CC"); // NOLINT(concurrency-mt-unsafe): one thread
    return cc != nullptr && *cc != '\0' ? std::string(cc) : std::string("cc");
}

BuildResult build_program(const BuildRequest& r) {
    BuildResult out;
    std::error_code ec;
    const std::filesystem::path c_dir = r.build_dir / "c";
    std::filesystem::create_directories(c_dir, ec);
    if (ec) {
        out.error = "cannot create `" + c_dir.string() + "`: " + ec.message();
        return out;
    }
    const std::filesystem::path c_file = c_dir / (r.name + ".c");
    if (!write_file(c_file, r.c_source) ||
        !write_file(c_dir / "keel_rt.h", cgen::runtime_header()) ||
        !write_file(c_dir / "keel_rt.c", cgen::runtime_source()) ||
        !write_file(c_dir / "keel_rt_free.c", cgen::runtime_freestanding_source())) {
        out.error = "cannot write the C files in `" + c_dir.string() + "`";
        return out;
    }
    if (r.emit_c_only) {
        out.ok = true;
        return out;
    }
    // keel-build(1): keel.toml's build.opt for every build, else 1, and 2 with --release.
    const int level = r.opt.value_or(r.release ? 2 : 1);
    if (freestanding(r.target)) {
        const bool linked = r.linker_script.has_value();
        out.binary =
            !r.output.empty() ? r.output : r.build_dir / (r.name + (linked ? ".elf" : ".o"));
        std::string inputs;
        if (r.boot) {
            inputs += " " + quote(r.boot->string()); // linked first: it holds the entry
        }
        if (linked) {
            inputs +=
                " " + quote(c_file.string()) + " " + quote((c_dir / "keel_rt_free.c").string());
        } else { // one relocatable object: a unit that holds both
            const std::filesystem::path unit = c_dir / (r.name + ".free.c");
            if (!write_file(unit, "#include \"" + r.name + ".c\"\n#include \"keel_rt_free.c\"\n")) {
                out.error = "cannot write the C files in `" + c_dir.string() + "`";
                return out;
            }
            inputs += " -c " + quote(unit.string());
        }
        const std::string command = freestanding_command(r) + " -std=c11 -O" +
                                    std::to_string(level) + inputs + " -o " +
                                    quote(out.binary.string());
        out.cc_status = capture(command, out.cc_output, /*merge=*/true);
        out.cc_command = command;
        out.ok = out.cc_status == 0;
        return out;
    }
    out.binary = r.output.empty() ? r.build_dir / r.name : r.output;
    // $CC may carry options of its own (`clang -fsanitize=undefined`): it is not quoted.
    const std::string command = (r.cc ? *r.cc : c_compiler()) + " -std=c11 -O" +
                                std::to_string(level) + " " + quote(c_file.string()) + " " +
                                quote((c_dir / "keel_rt.c").string()) + " -o " +
                                quote(out.binary.string());
    out.cc_status = capture(command, out.cc_output, /*merge=*/true);
    out.cc_command = command;
    out.ok = out.cc_status == 0;
    return out;
}

int run_program(const std::filesystem::path& binary, const std::vector<std::string_view>& args,
                std::ostream& out) {
    std::string command = quote(binary.string());
    for (const std::string_view a : args) {
        command += " " + quote(a);
    }
    std::string output;
    const int status = capture(command, output, /*merge=*/false);
    out << output;
    return status;
}

} // namespace keel::driver
