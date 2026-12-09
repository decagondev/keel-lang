// Laws of the `keel` command line (KEEL-050), on generated argument lists.
//   DRV-001  every command line exits 0, 1 or 2, never 3 or more. An exit 2 is explained: an
//            invocation problem by usage or one `keel` line on stderr with nothing on stdout, a
//            project problem by a D diagnostic on stdout
//   DRV-002  an unknown command within the suggestion limit of exactly one nearest command is
//            answered with it; one close to none, or equally close to two, gets no suggestion
#include "keel/driver.h"
#include "keel/resolve.h"
#include "law.h"

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace {

// The laws run keel on random command lines: in a fresh, empty directory per process, so a proof
// cache (KEEL-038) or a `-C` directory is never left in, or read from, the build tree.
const bool kFreshDirectory = [] {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("keel-driver-laws-" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    std::filesystem::current_path(dir, ec);
    return !ec;
}();

struct Result {
    int code = -1;
    std::string out;
    std::string err;
};

Result invoke(const std::vector<std::string>& args) {
    const std::vector<std::string_view> views(args.begin(), args.end());
    std::ostringstream out;
    std::ostringstream err;
    Result r;
    r.code = keel::driver::run(views, {.out = &out, .err = &err});
    r.out = out.str();
    r.err = err.str();
    return r;
}

std::vector<std::string> command_names() {
    std::vector<std::string> names{"help"};
    for (const keel::driver::Command& c : keel::driver::commands()) {
        names.emplace_back(c.name);
    }
    return names;
}

// Words a command line is made of: commands, their typos, options right and wrong, values, files
// that exist and files that do not, `--`, `-`, and arbitrary text.
rc::Gen<std::string> word() {
    const std::string add = std::string(KEEL_SOURCE_DIR) + "/examples/add.kl";
    const std::string bad = std::string(KEEL_SOURCE_DIR) + "/tests/regress/types/T0001.kl";
    const std::string syntax = std::string(KEEL_SOURCE_DIR) + "/tests/regress/parse/P0001.kl";
    std::vector<std::string> fixed = command_names();
    for (const char* w : {"chek",
                          "bulid",
                          "--version",
                          "--help",
                          "-h",
                          "-q",
                          "--quiet",
                          "--diag=json",
                          "--diag=human",
                          "--diag=sarif",
                          "--diag=xml",
                          "--diag",
                          "--color=always",
                          "--color=never",
                          "--color",
                          "-C",
                          "/",
                          "--dump-tokens",
                          "--dump-ast",
                          "--dump-hir",
                          "--dump-kir",
                          "--stop-after=lex",
                          "--stop-after=parse",
                          "--stop-after=resolve",
                          "--stop-after=types",
                          "--stop-after=",
                          "--",
                          "-",
                          "",
                          "/no/such.kl",
                          "--unknown"}) {
        fixed.emplace_back(w);
    }
    fixed.push_back(add);
    fixed.push_back(bad);
    fixed.push_back(syntax);
    fixed.push_back(std::string(KEEL_SOURCE_DIR) + "/examples");
    return rc::gen::weightedOneOf<std::string>(
        {{6, rc::gen::elementOf(fixed)}, {1, rc::gen::arbitrary<std::string>()}});
}

} // namespace

LAW("DRV-001",
    "every command line exits 0, 1 or 2, and an exit 2 is explained: on stderr alone for the "
    "invocation, by a D diagnostic for the project",
    [] {
        auto args = *rc::gen::container<std::vector<std::string>>(
            *rc::gen::inRange<std::size_t>(0, 6), word());
        // keel fmt writes the files it is given, and some words are files of this repository:
        // with --check after it, it reads them and writes nothing (KEEL-100).
        if (const auto f = std::find(args.begin(), args.end(), "fmt"); f != args.end()) {
            args.insert(f + 1, "--check");
        }
        // keel doc writes its pages, by default under the directory -C names: into a scratch
        // directory instead (KEEL-101).
        if (const auto d = std::find(args.begin(), args.end(), "doc"); d != args.end()) {
            const std::string to =
                (std::filesystem::temp_directory_path() / "keel-drv-doc").string();
            args.insert(d + 1, {"-o", to});
        }
        for (const auto& a : args) {
            ::rc::detail::log() << "[" << a << "] ";
        }
        const Result r = invoke(args);
        ::rc::detail::log() << "\nexit " << r.code << "\nstderr: " << r.err;
        RC_ASSERT(r.code >= 0);
        RC_ASSERT(r.code <= 2);
        if (r.code == 2 && r.out.find("D0003") != std::string::npos) {
            RC_ASSERT(r.err.empty()); // a project problem: a D diagnostic, in the --diag format
        } else if (r.code == 2) {     // an invocation problem: usage or one `keel...` line
            RC_ASSERT((r.err.starts_with("usage: keel") || r.err.starts_with("keel")));
            RC_ASSERT(r.out.empty());
        }
    });

LAW("DRV-002",
    "an unknown command with one nearest command within the limit is answered with it, and one "
    "close to none or equally close to two gets no suggestion",
    [] {
        const std::vector<std::string> names = command_names();
        const std::string base = *rc::gen::elementOf(names);
        std::string typo = base; // one to three edits: inside the limit, at it, and past it
        const int edits = *rc::gen::inRange(1, 4);
        for (int e = 0; e < edits; ++e) {
            const auto at = *rc::gen::inRange<std::size_t>(0, typo.size() + 1);
            const char c = *rc::gen::inRange('a', static_cast<char>('z' + 1));
            const int kind = *rc::gen::inRange(0, 3);
            if (kind == 0) {
                typo.insert(at, 1, c);
            } else if (kind == 1 && at < typo.size()) {
                typo[at] = c;
            } else if (at < typo.size()) {
                typo.erase(at, 1);
            }
        }
        RC_PRE(!typo.empty());
        RC_PRE(std::find(names.begin(), names.end(), typo) == names.end());
        ::rc::detail::log() << base << " -> " << typo << "\n";
        const std::size_t limit = typo.size() <= 4 ? 1 : 2;
        std::size_t best = limit + 1;
        std::vector<std::string> nearest;
        for (const std::string& n : names) {
            const std::size_t d = keel::resolve::edit_distance(typo, n);
            if (d < best) {
                best = d;
                nearest = {n};
            } else if (d == best) {
                nearest.push_back(n);
            }
        }
        const Result r = invoke({typo});
        RC_ASSERT(r.code == 2);
        if (best <= limit && nearest.size() == 1) {
            RC_ASSERT(r.err ==
                      "keel: unknown command `" + typo + "`; did you mean `" + nearest[0] + "`?\n");
        } else {
            RC_ASSERT(r.err.find("did you mean") == std::string::npos);
        }
    });
