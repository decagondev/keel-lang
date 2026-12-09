// The `keel` executable: hands the command line and the terminal's facts to keel::driver::run.
#include "keel/driver.h"
#include "keel/lsp.h"

#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>
#include <unistd.h>
#include <vector>

int main(int argc, char** argv) {
    const std::span<char*> raw(argv, static_cast<std::size_t>(argc));
    const std::vector<std::string_view> args(raw.begin() + 1, raw.end());
    const char* no_color = std::getenv("NO_COLOR"); // NOLINT(concurrency-mt-unsafe): one thread
    const keel::driver::Io io{.in = &std::cin,
                              .out = &std::cout,
                              .err = &std::cerr,
                              .out_is_terminal = isatty(STDOUT_FILENO) != 0,
                              .no_color = no_color != nullptr && *no_color != '\0'};
    keel::driver::install_internal_error_handler(); // a failed assertion exits 3 (keel(1))
    // The composition root (docs/architecture/10-driver.md section 3): the one place that chooses
    // concrete implementations: the passes, the solver and the language server (keel_lsp).
    const keel::driver::Toolchain tools{.check_pipeline = keel::driver::front_end_pipeline,
                                        .solver = keel::smt::make_z3_solver,
                                        .lsp = keel::lsp::serve};
    const int code = keel::driver::run(args, io, tools);
    std::cout.flush();
    return code;
}
