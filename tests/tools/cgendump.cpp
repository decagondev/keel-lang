// cgendump: the C backend on a program that type-checks, *without proving it*, for testing code
// generation ahead of the prover (KEEL-056 before KEEL-036/037). Usage:
//   cgendump <file.kl> <dir>
// Writes <dir>/<name>.c, keel_rt.h and keel_rt.c: what `keel build --emit c` writes, minus the
// proof. A program the prover would reject can reach the backend here, so the C may contain the
// undefined behaviour the proof rules out: the tests that use it must be correct programs.
// Exit 0 when written, 1 when the program has errors, 2 on bad usage, 3 when the backend refuses.
#include "keel/cgen.h"
#include "keel/diag.h"
#include "keel/erase.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

bool write(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
    return static_cast<bool>(out);
}

} // namespace

int main(int argc, char** argv) {
    const bool paranoid = argc == 4 && std::string_view(argv[3]) == "--paranoid";
    if (argc != 3 && !paranoid) {
        std::cerr << "usage: cgendump <file.kl> <dir> [--paranoid]\n";
        return 2;
    }
    const std::filesystem::path file = argv[1];
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        std::cerr << "cgendump: cannot read " << file << "\n";
        return 2;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    keel::SourceMap sources;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const keel::FileId f = sources.add(file.string(), text);
    const auto tokens = keel::lex::lex(f, sources.text(f), names, sink);
    const auto& m = keel::parse::parse(f, tokens, names, arena, sink);
    const auto r = keel::resolve::resolve(m, names, sink);
    auto typing = keel::types::check(m, r, names, sink);
    if (!sink.reported().empty()) {
        std::cerr << keel::HumanRenderer({.color = false}).render(sink.reported(), sources);
        return 1;
    }
    const keel::hir::Module exec = keel::erase::erase(keel::types::lower(m, r, names, typing),
                                                      {.paranoid = paranoid, .tests = false});
    const std::string stem = file.stem().string();
    const auto out = keel::cgen::emit_c(exec, names, sources,
                                        {.module = stem,
                                         .source_path = file.string(),
                                         .paranoid = paranoid,
                                         .tests = std::nullopt});
    if (!out.problems.empty()) {
        for (const std::string& p : out.problems) {
            std::cerr << "cgendump: " << p << "\n";
        }
        return 3;
    }
    const std::filesystem::path dir = argv[2];
    std::filesystem::create_directories(dir);
    if (!write(dir / (stem + ".c"), out.c) ||
        !write(dir / "keel_rt.h", keel::cgen::runtime_header()) ||
        !write(dir / "keel_rt.c", keel::cgen::runtime_source())) {
        std::cerr << "cgendump: cannot write into " << dir << "\n";
        return 2;
    }
    return 0;
}
