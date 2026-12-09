// Unit tests for the `keel` command line (KEEL-050): keel(1) and keel-check(1), through
// keel::driver::run with string streams, so every exit code and message is checked in-process.
#include "keel/diag.h"
#include "keel/driver.h"
#include "keel/support.h"

#include <doctest/doctest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <unistd.h>

#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

// Every test process starts in a fresh, empty directory: `keel prove` keeps its proof cache in the
// current directory (KEEL-038), and a cache left by another process, or by a mutant under
// mutation testing, must never decide a test.
const bool kFreshDirectory = [] {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("keel-driver-test-" + std::to_string(::getpid()));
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

Result invoke(std::vector<std::string_view> args, bool terminal = false, bool no_color = false) {
    std::ostringstream out;
    std::ostringstream err;
    Result r;
    r.code = keel::driver::run(
        args, {.out = &out, .err = &err, .out_is_terminal = terminal, .no_color = no_color});
    r.out = out.str();
    r.err = err.str();
    return r;
}

const std::string kExamples = std::string(KEEL_SOURCE_DIR) + "/examples";
const std::string kAdd = kExamples + "/add.kl";

} // namespace

TEST_CASE("--version, --help and help: exit 0 on stdout") {
    const Result v = invoke({"--version"});
    CHECK(v.code == 0);
    CHECK(v.out.starts_with("keel 0.0.0 (z3 "));
    CHECK(v.err.empty());
    CHECK(invoke({"check", "--version"}).out == v.out); // options may follow the command
    const Result h = invoke({"--help"});
    CHECK(h.code == 0);
    CHECK(h.out.find("  check     parse, resolve, type-check, ownership-check\n") !=
          std::string::npos);
    CHECK(h.out.find("  test      prove + run `test` blocks\n") != std::string::npos); // KEEL-060
    CHECK(h.out.find("  fmt       format source\n") != std::string::npos);             // KEEL-100
    CHECK(h.out.find("  doc       generate API docs\n") != std::string::npos);         // KEEL-101
    CHECK(h.out.find("  lsp       language server\n") != std::string::npos);           // KEEL-102
    CHECK(h.out.find("  guide     print keel-agents(7)\n") != std::string::npos);      // KEEL-105
    CHECK(h.out.find("(W") == std::string::npos); // every command is built
    CHECK(invoke({"help"}).out == h.out);
    CHECK(invoke({"help", "check"}).out.starts_with("usage: keel check"));
    CHECK(invoke({"check", "--help"}).out == invoke({"help", "check"}).out);
    CHECK(invoke({"-h", "check"}).out == invoke({"help", "check"}).out);
}

TEST_CASE("keel alone prints the usage on stderr and exits 2") {
    const Result r = invoke({});
    CHECK(r.code == 2);
    CHECK(r.out.empty());
    CHECK(r.err.starts_with("usage: keel <command>"));
}

TEST_CASE("unknown commands and options exit 2 with a did-you-mean, on stderr only") {
    CHECK(invoke({"chek"}).err == "keel: unknown command `chek`; did you mean `check`?\n");
    CHECK(invoke({"chek"}).code == 2);
    CHECK(invoke({"chek"}).out.empty());
    CHECK(invoke({"bulid"}).err == "keel: unknown command `bulid`; did you mean `build`?\n");
    CHECK(invoke({"hepl"}).err == "keel: unknown command `hepl`; did you mean `help`?\n");
    CHECK(invoke({"xyzzy"}).err ==
          "keel: unknown command `xyzzy` (`keel --help` lists them)\n"); // nothing close
    CHECK(invoke({"help", "chek"}).err == "keel: unknown command `chek`; did you mean `check`?\n");
    // The rule's edges: a short word gets one edit, not two; a tie gets nothing.
    CHECK(invoke({"qqn"}).err == "keel: unknown command `qqn` (`keel --help` lists them)\n");
    CHECK(invoke({"chxxk"}).err == "keel: unknown command `chxxk`; did you mean `check`?\n");
    CHECK(invoke({"aelsp"}).err ==
          "keel: unknown command `aelsp` (`keel --help` lists them)\n"); // help and lsp, 2 each
    // `--` ends the options: after it, `--version` is a word.
    CHECK(invoke({"--", "--version"}).err ==
          "keel: unknown command `--version` (`keel --help` lists them)\n");
    CHECK(invoke({"--", "--version"}).code == 2);
    CHECK(invoke({"--", "--version"}).out.empty());
    CHECK(invoke({"--colour=never", "check"}).err ==
          "keel: unknown option `--colour=never`; did you mean `--color`?\n");
    CHECK(invoke({"check", "--dump-ats", kAdd}).err ==
          "keel: unknown option `--dump-ats` for `keel check`; did you mean `--dump-ast`?\n");
    CHECK(invoke({"--diag=xml", "check"}).err ==
          "keel: `--diag` takes `human`, `json` or `sarif`, not `xml`\n");
    CHECK(invoke({"--color=sometimes"}).code == 2);
    CHECK(invoke({"-C"}).err == "keel: `-C` needs a directory\n");
}

TEST_CASE("a command that is not built names its page and wave, and exits 2") {
    for (const keel::driver::Command& c : keel::driver::commands()) {
        if (c.implemented) {
            continue;
        }
        const Result r = invoke({c.name});
        CHECK(r.code == 2);
        CHECK(r.out.empty());
        CHECK(r.err == "keel " + std::string(c.name) + ": not implemented yet (keel-" +
                           std::string(c.name) + "(1), wave " + std::string(c.wave) + ")\n");
    }
}

TEST_CASE("keel check: exit 0 for a good file, 1 for errors, 2 when it cannot start") {
    CHECK(invoke({"check", kAdd}).code == 0);
    CHECK(invoke({"check", kAdd}).out.empty()); // success is quiet
    CHECK(invoke({"-C", kExamples, "check", "add.kl"}).code == 0);
    CHECK(invoke({"check", "--diag=json", kAdd}).out ==
          "{\"schema\":1,\"keel\":\"0.0.0\"}\n{\"summary\":{\"errors\":0,\"warnings\":0,\"notes\":"
          "0}}\n");
    const std::string bad = std::string(KEEL_SOURCE_DIR) + "/tests/regress/types/T0001.kl";
    const Result r = invoke({"check", bad});
    CHECK(r.code == 1);
    CHECK(r.out.find("error[T0001]") != std::string::npos);
    CHECK(r.out.find("--> " + bad + ":") != std::string::npos); // the path as given
    CHECK(invoke({"check", "/no/such/file.kl"}).err == "keel: cannot read `/no/such/file.kl`\n");
    CHECK(invoke({"check", kExamples}).code == 2);
    CHECK(invoke({"check", kAdd, kAdd}).err ==
          "keel: `keel check` takes one file or package until modules can span files (KEEL-025)\n");
    const Result sarif = invoke({"check", "--diag=sarif", kAdd}); // KEEL-104: one SARIF log
    CHECK(sarif.code == 0);
    CHECK(sarif.out.starts_with("{\"$schema\":"));
    CHECK(sarif.out.find("\"results\":[]") != std::string::npos);
    CHECK(sarif.out.ends_with("}\n"));
    CHECK(invoke({"run", "--diag=sarif", kAdd}).code == 2);
}

TEST_CASE("keel check with no file looks for keel.toml and reports D0003 without one") {
    const Result r = invoke({"-C", "/", "check"});
    CHECK(r.code == 2);
    CHECK(r.out.find("error[D0003]: no keel.toml in this directory or any parent") !=
          std::string::npos);
    const Result j = invoke({"-C", "/", "--diag=json", "check"});
    CHECK(j.out.find("\"code\":\"D0003\"") != std::string::npos);
}

TEST_CASE("keel check: dumps stop at their stage, and the option rules of keel-check(1)") {
    const Result tokens = invoke({"check", "--dump-tokens", kAdd});
    CHECK(tokens.code == 0);
    CHECK(tokens.out.find(" end fn\n") != std::string::npos);
    CHECK(invoke({"check", "--dump-ast", kAdd}).out.starts_with("module 1:1"));
    CHECK(invoke({"check", "--dump-hir", kAdd}).out.starts_with("exec fn add("));
    // A dump implies its stage: a type error after the tokens is not reported.
    const std::string bad = std::string(KEEL_SOURCE_DIR) + "/tests/regress/types/T0001.kl";
    CHECK(invoke({"check", "--dump-tokens", bad}).code == 0);
    CHECK(invoke({"check", "--stop-after=parse", bad}).code == 0);
    CHECK(invoke({"check", "--stop-after=types", bad}).code == 1);
    CHECK(invoke({"check", "--dump-hir", bad}).out.find("exec fn") == std::string::npos);
    CHECK(invoke({"check", "--dump-tokens", "--stop-after=types", bad}).code == 1); // later is fine
    CHECK(invoke({"check", "--dump-ast", "--stop-after=lex", kAdd}).err ==
          "keel: `--dump-ast` needs a stage that `--stop-after` stops before\n");
    CHECK(invoke({"check", "--dump-ast", "--diag=json", kAdd}).code == 2);
    CHECK(invoke({"check", "--dump-ast", "--diag=json", kAdd}).out.empty());
    CHECK(invoke({"check", "--dump-tokens", "--dump-ast", kAdd}).code == 2);
    CHECK(invoke({"check", "--dump-hir", "--stop-after=types", kAdd}).code == 2);
    CHECK(invoke({"check", "--dump-kir", kAdd})
              .out.starts_with("fn add(_1, _2) -> u64 {")); // KEEL-070
    CHECK(invoke({"check", "--dump-kir", "--stop-after=types", kAdd}).code == 2);
    CHECK(invoke({"check", "--stop-after=prove", kAdd}).err ==
          "keel: `--stop-after` takes `lex`, `parse`, `resolve` or `types`, not `prove`\n");
}

TEST_CASE("--color and -q decide what human output looks like") {
    const std::string bad = std::string(KEEL_SOURCE_DIR) + "/tests/regress/types/T0001.kl";
    const auto coloured = [](const Result& r) { return r.out.find("\x1b[") != std::string::npos; };
    CHECK(!coloured(invoke({"check", bad})));                  // auto, not a terminal
    CHECK(coloured(invoke({"check", bad}, true)));             // auto, a terminal
    CHECK(!coloured(invoke({"check", bad}, true, true)));      // NO_COLOR
    CHECK(coloured(invoke({"--color=always", "check", bad}))); // always
    CHECK(!coloured(invoke({"--color=never", "check", bad}, true)));
    const std::string warns = std::string(KEEL_SOURCE_DIR) + "/tests/regress/resolve/W0003.kl";
    const Result loud = invoke({"check", warns});
    const Result quiet = invoke({"-q", "check", warns});
    CHECK(loud.out.find("warning[W0003]") != std::string::npos);
    CHECK(loud.code == 0); // warnings are not errors
    CHECK(quiet.out.find("warning[W0003]") == std::string::npos);
    CHECK(invoke({"-q", "--diag=json", "check", warns}).out.find("W0003") != std::string::npos);
}

TEST_CASE("keel prove: exit 0 when everything is proven, 1 with V diagnostics, 2 for its options") {
    const std::string add = std::string(KEEL_SOURCE_DIR) + "/examples/add.kl";
    const std::string bug = std::string(KEEL_SOURCE_DIR) + "/examples/overflow_bug.kl";
    const Result ok = invoke({"prove", add});
    CHECK(ok.code == 0);
    CHECK(ok.out == "proved 2 obligations\n");
    CHECK(invoke({"-q", "prove", add}).out.empty());
    CHECK(invoke({"prove", "--diag=json", add}).out ==
          "{\"schema\":1,\"keel\":\"0.0.0\"}\n{\"summary\":{\"errors\":0,\"warnings\":0,\"notes\":"
          "0}}\n");
    const Result bad = invoke({"prove", "--diag=json", bug});
    CHECK(bad.code == 1);
    CHECK(bad.out.find("\"code\":\"V0003\"") != std::string::npos);
    CHECK(bad.out.find("\"counterexample\":{") != std::string::npos);
    CHECK(invoke({"prove", "--fail-fast", "--timeout", "500", add}).code == 0);
    CHECK(invoke({"prove", "--timeout=500", add}).code == 0);
    CHECK(invoke({"prove", "--timeout", "soon", add}).err ==
          "keel: `--timeout` takes a number of milliseconds, not `soon`\n");
    for (const auto* j : {"-j4", "-j=4", "-j1"}) { // KEEL-035; `-j 4` arrives joined as -j=4
        CHECK(invoke({"prove", j, add}).code == 0);
    }
    CHECK(invoke({"prove", "-j", "4", add}).code == 0);
    CHECK(invoke({"prove", "-j0", add}).err ==
          "keel: `-j` takes a number of workers, at least 1, not `0`\n");
    CHECK(invoke({"prove", "-j", "many", add}).err ==
          "keel: `-j` takes a number of workers, at least 1, not `many`\n");
    CHECK(invoke({"prove", "--explain", "f", add}).err ==
          "keel: `--explain`: no function `f` in " + add + "\n");
    CHECK(invoke({"prove", "--stability", "65", add}).err ==
          "keel: `--stability` takes a number of seeds, 1 to 64, not `65`\n");
    CHECK(invoke({"prove", "--cross", "yices", add}).err ==
          "keel: `--cross` takes a solver, z3 or cvc5, not `yices`\n");
    CHECK(invoke({"prove", "--fail-fats", add}).err ==
          "keel: unknown option `--fail-fats` for `keel prove`; did you mean `--fail-fast`?\n");
    CHECK(invoke({"check", "--fail-fast", add}).code == 2); // a prove option, not a check one
    // A program with check errors is not proved: only those errors.
    const std::string t1 = std::string(KEEL_SOURCE_DIR) + "/tests/regress/types/T0001.kl";
    const Result typed = invoke({"prove", "--diag=json", t1});
    CHECK(typed.code == 1);
    CHECK(typed.out.find("\"code\":\"V") == std::string::npos);
}

TEST_CASE("keel build and keel run: their options, and the targets") {
    const std::string add = std::string(KEEL_SOURCE_DIR) + "/examples/add.kl";
    CHECK(invoke({"build", "--target", "wasm", add}).err ==
          "keel: unknown target `wasm`; the targets are native, freestanding-x86_64 and "
          "freestanding-riscv64\n");
    // keel-run(1): build's own options are refused by name, not offered back as a guess
    CHECK(invoke({"run", "--target", "freestanding-x86_64", add}).err ==
          "keel: `--target` is for `keel build`, not `keel run`\n");
    CHECK(invoke({"test", "-o", "x", add}).err ==
          "keel: `-o` is for `keel build`, not `keel test`\n");
    CHECK(invoke({"check", "--paranoid", add}).code == 2); // build's and run's (KEEL-059)
    for (const std::string_view cmd : {"build", "run"}) {  // accepted: what fails is the file
        const Result r = invoke({cmd, "--paranoid", "/no/such/file.kl"});
        CHECK(r.err.find("paranoid") == std::string::npos);
        CHECK(r.err.find("no/such/file.kl") != std::string::npos);
    }
    CHECK(invoke({"build", "--emit", "asm", add}).err == "keel: `--emit` takes `c`, not `asm`\n");
    CHECK(invoke({"run", "--emit", "c", add}).code == 2); // build's own option
    CHECK(invoke({"build", "--releas", add}).err ==
          "keel: unknown option `--releas` for `keel build`; did you mean `--release`?\n");
    CHECK(invoke({"build", add, add}).err ==
          "keel: `keel build` takes one file or package until modules can span files (KEEL-025)\n");
    CHECK(invoke({"help", "run"}).out.starts_with("usage: keel run [options] <file.kl> [args...]"));
}

TEST_CASE("keel prove -j: the workers the engine gets (one solver each)") {
    const std::string corpus = std::string(KEEL_SOURCE_DIR) + "/tests/proofs/must_pass/arrays.kl";
    const auto solvers_made = [&](std::string_view j) {
        std::atomic<int> made{0};
        keel::driver::Toolchain tools;
        tools.solver = [&] {
            made.fetch_add(1);
            return keel::smt::make_z3_solver();
        };
        std::ostringstream out;
        std::ostringstream err;
        const std::vector<std::string_view> args{"prove", "--no-cache", j, corpus}; // -j, not cache
        CHECK(keel::driver::run(args, {.out = &out, .err = &err}, tools) == 0);
        return made.load();
    };
    CHECK(solvers_made("-j1") == 1); // one worker: one solver for all 87 obligations
    CHECK(solvers_made("-j2") == 2); // 87 obligations: both workers take some
}

TEST_CASE("keel prove: a warm cache needs no solver, and editing one body re-proves only it") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("keel-drv-cache-" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    const auto write = [&](const std::string& g_body) {
        std::ofstream(dir / "two.kl") << "fn f(a: u32, b: u32) -> u32\n"
                                         "    requires a + b <= 1000\n"
                                         "    ensures result == a + b\n"
                                         "= a + b\n\n"
                                         "fn g(x: u32) -> u32\n"
                                         "    requires x < 100\n"
                                         "    ensures result > x\n"
                                      << g_body;
    };
    struct Count {
        int made = 0;
        int checks = 0;
    };
    const auto prove = [&](bool no_cache) {
        Count c;
        keel::driver::Toolchain tools;
        auto counter = std::make_shared<std::atomic<int>>(0);
        tools.solver = [&c, counter] {
            ++c.made;
            struct Counting final : keel::smt::ISolver {
                std::unique_ptr<keel::smt::ISolver> z3 = keel::smt::make_z3_solver();
                std::shared_ptr<std::atomic<int>> n;
                [[nodiscard]] std::string name() const override { return z3->name(); }
                [[nodiscard]] std::string version() const override { return z3->version(); }
                [[nodiscard]] keel::smt::SolverResult check(const keel::logic::Query& q,
                                                            const keel::smt::Limits& l) override {
                    n->fetch_add(1);
                    return z3->check(q, l);
                }
            };
            auto s = std::make_unique<Counting>();
            s->n = counter;
            return s;
        };
        std::ostringstream out;
        std::ostringstream err;
        std::vector<std::string_view> args{"prove", "-C"};
        const std::string d = dir.string();
        args.push_back(d);
        if (no_cache) {
            args.push_back("--no-cache");
        }
        args.push_back("two.kl");
        CHECK(keel::driver::run(args, {.out = &out, .err = &err}, tools) == 0);
        c.checks = counter->load();
        return c;
    };
    write("= x + 1\n");
    const Count cold = prove(false);
    CHECK(cold.checks > 0);
    const Count warm = prove(false);
    CHECK(warm.made == 0); // KEEL-038 acceptance: nothing to prove, no solver (hence fast)
    CHECK(warm.checks == 0);
    CHECK(prove(true).checks == cold.checks); // --no-cache proves everything again
    // g's body changes: exactly g's obligations are proven again, f's come from the cache
    write("= x + 2\n");
    const Count edited = prove(false);
    std::ofstream(dir / "two.kl") << "fn g(x: u32) -> u32\n    requires x < 100\n"
                                     "    ensures result > x\n= x + 2\n";
    const Count g_alone = prove(true); // g's own obligations, nothing cached
    CHECK(g_alone.checks > 0);
    CHECK(edited.checks == g_alone.checks);
    CHECK(edited.checks < cold.checks);
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("-C must name an existing directory, which nothing creates") {
    CHECK(kFreshDirectory);
    const Result r = invoke({"-C", "no/such/dir", "prove", kAdd});
    CHECK(r.code == 2);
    CHECK(r.err == "keel: `-C`: no such directory `no/such/dir`\n");
    CHECK(!std::filesystem::exists("no"));
    std::filesystem::create_directories("a/b");
    CHECK(invoke({"-C", "a", "-C", "b", "check", kAdd}).code == 0); // combine: a/b
}

TEST_CASE("keel prove --timings: totals and the cache's share, then the slowest, on stderr") {
    CHECK(kFreshDirectory);
    const std::string arrays = std::string(KEEL_SOURCE_DIR) + "/tests/proofs/must_pass/arrays.kl";
    const Result cold = invoke({"prove", "--timings", arrays});
    CHECK(cold.code == 0);
    CHECK(cold.out == "proved 87 obligations\n"); // timings never on stdout
    std::istringstream lines(cold.err);
    std::string first;
    std::getline(lines, first);
    CHECK(first.starts_with("timings: 87 obligations, "));
    const std::string on = " ms of solving on " + std::to_string(keel::ThreadPool::hardware()) +
                           (keel::ThreadPool::hardware() == 1 ? " worker" : " workers");
    CHECK(first.ends_with(on + ", 0 from the cache"));
    int slow = 0;
    for (std::string l; std::getline(lines, l);) {
        CHECK(l.starts_with("  "));
        CHECK(l.find(" ms  V00") != std::string::npos);
        CHECK(l.find(" in ") != std::string::npos);
        ++slow;
    }
    CHECK(slow == 10);
    const Result warm = invoke({"prove", "--timings", arrays}); // the cache, in this directory
    CHECK(warm.err == "timings: 87 obligations, 0" + on + ", 87 from the cache\n");
    // the worker count is -j's (keel-prove(1) TIMINGS)
    CHECK(invoke({"prove", "--timings", "-j3", arrays}).err ==
          "timings: 87 obligations, 0 ms of solving on 3 workers, 87 from the cache\n");
}

TEST_CASE("keel prove --smt-out: one replayable file per obligation with a query") {
    CHECK(kFreshDirectory);
    const std::string fails =
        std::string(KEEL_SOURCE_DIR) + "/tests/regress/prove/Inputs/explain-fails.kl";
    CHECK(invoke({"prove", "--no-cache", "--smt-out", "q", fails}).code == 1);
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator("q")) {
        names.push_back(e.path().filename().string());
    }
    // bad's overflow has a query; through_a_call's assignment is unsupported, so has none
    CHECK(names == std::vector<std::string>{"0001-bad-V0003.smt2"});
    std::ifstream in("q/0001-bad-V0003.smt2");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.starts_with("; keel prove: obligation 1 of 2, V0003 in bad at "));
    CHECK(text.find(
              "\n; keel: sat (a counterexample)\n(set-option :timeout 2000)\n(set-logic ALL)") !=
          std::string::npos);
    CHECK(text.ends_with("(check-sat)\n"));
    CHECK(invoke({"prove", "--smt-out", "", fails}).err == "keel: `--smt-out` needs a directory\n");
    CHECK(invoke({"prove", "--explain=", fails}).err ==
          "keel: `--explain` needs a function name\n");
}

TEST_CASE("keel explain: every registered code has an entry, in the binary") {
    // KEEL-103's acceptance with DIAG-003: a code with no keel-errors(7) section fails here
    for (const keel::Code c : keel::all_codes()) {
        const std::string code(keel::code_name(c));
        const Result r = invoke({"explain", code});
        CHECK_MESSAGE(r.code == 0, code);
        CHECK_MESSAGE(r.out.starts_with(code + ": " + std::string(keel::code_title(c)) + "\n\n"),
                      code);
        CHECK_MESSAGE(r.out.find("Meaning:") != std::string::npos, code);
        CHECK_MESSAGE(r.out.find("**") == std::string::npos, code); // plain text
    }
}

// ---- Packages (keel.toml(5), keel-new(1), KEEL-055)

namespace {

std::string slurp(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

} // namespace

TEST_CASE("keel new writes a package that runs: keel new demo && cd demo && keel run") {
    std::filesystem::remove_all("pk");
    std::filesystem::create_directories("pk");
    const Result made = invoke({"-C", "pk", "new", "demo"});
    CHECK(made.code == 0);
    CHECK(made.out == "created package `demo` in demo/\n");
    for (const char* f : {"keel.toml", "src/main.kl", "AGENTS.md", ".gitignore"}) {
        CHECK_MESSAGE(std::filesystem::exists(std::filesystem::path("pk/demo") / f), f);
    }
    CHECK(slurp("pk/demo/.gitignore").find("\n.keel/\n") != std::string::npos);
    CHECK(slurp("pk/demo/AGENTS.md").find("keel-agents(7)") != std::string::npos);
    CHECK(slurp("pk/demo/keel.toml").find("name = \"demo\"") != std::string::npos);
    // the acceptance: from the package root, and from below it
    CHECK(invoke({"-C", "pk/demo", "run"}).out == "hello, demo\n");
    const Result below = invoke({"-C", "pk/demo/src", "build"});
    CHECK(below.code == 0);
    CHECK(below.out == "built ../.keel/build/demo\n"); // under the root, named after the package
    CHECK(std::filesystem::exists("pk/demo/.keel/build/c/demo.c"));
    // a package directory as the path; the program's arguments after `--`
    CHECK(invoke({"-C", "pk", "run", "demo"}).out == "hello, demo\n");
    CHECK(invoke({"-C", "pk/demo", "check"}).code == 0);
    CHECK(invoke({"-C", "pk/demo", "prove"}).out == "proved 0 obligations\n");
    // a library: proves, but has no program
    const Result lib = invoke({"-C", "pk", "new", "--lib", "ring"});
    CHECK(lib.out == "created library `ring` in ring/\n");
    CHECK(std::filesystem::exists("pk/ring/src/lib.kl"));
    CHECK(!std::filesystem::exists("pk/ring/src/main.kl"));
    CHECK(invoke({"-C", "pk", "prove", "ring"}).out == "proved 2 obligations\n");
    CHECK(std::filesystem::exists("pk/ring/.keel/cache/proofs")); // under the package root
    CHECK(!std::filesystem::exists("pk/.keel"));
    const Result no_main = invoke({"-C", "pk", "build", "ring"});
    CHECK(no_main.code == 1);
    CHECK(no_main.out.find("error[C0002]: `ring/src/lib.kl` has no `fn main()`") !=
          std::string::npos);
    CHECK(invoke({"-C", "pk", "-q", "new", "quiet"}).out.empty());
    CHECK(invoke({"-C", "pk", "--diag=json", "new", "quiet2"}).out.empty());
}

TEST_CASE("keel new refuses what keel-new(1) refuses, and changes nothing then") {
    std::filesystem::remove_all("pn");
    std::filesystem::create_directories("pn/taken");
    CHECK(invoke({"-C", "pn", "new"}).err ==
          "keel: `keel new` needs a package name: `keel new demo`\n");
    CHECK(invoke({"-C", "pn", "new", "a", "b"}).err == "keel: `keel new` takes one package name\n");
    CHECK(invoke({"-C", "pn", "new", "9x"}).err ==
          "keel: `9x` is not a package name: a letter, then letters, digits, `_` and `-`\n");
    const Result taken = invoke({"-C", "pn", "new", "taken"});
    CHECK(taken.code == 2);
    CHECK(taken.err == "keel: `taken` already exists; `keel new` only creates new directories\n");
    CHECK(std::filesystem::is_empty("pn/taken"));
    CHECK(invoke({"-C", "pn", "new", "x", "--target=wasm"}).err ==
          "keel: unknown target `wasm`; the targets are native, freestanding-x86_64 and "
          "freestanding-riscv64\n");
    CHECK(invoke({"-C", "pn", "new", "x", "--target="}).err ==
          "keel: `--target` needs a target, such as `native`\n");
    CHECK(invoke({"-C", "pn", "new", "x", "--bin"}).err ==
          "keel: unknown option `--bin` for `keel new`\n");
    CHECK(!std::filesystem::exists("pn/x"));
    CHECK(invoke({"-C", "pn", "new", "x", "--target", "native"}).code == 0);
    // keel-new(1): a freestanding package exports kmain and has a @panic_handler, and no main
    CHECK(invoke({"-C", "pn", "new", "fx", "--target", "freestanding-riscv64"}).code == 0);
    std::ifstream toml("pn/fx/keel.toml");
    const std::string manifest(std::istreambuf_iterator<char>(toml), {});
    CHECK(manifest.find("target = \"freestanding-riscv64\"") != std::string::npos);
    std::ifstream src("pn/fx/src/main.kl");
    const std::string main_kl(std::istreambuf_iterator<char>(src), {});
    CHECK(main_kl.find("@export(\"kmain\")") != std::string::npos);
    CHECK(main_kl.find("@panic_handler") != std::string::npos);
    CHECK(main_kl.find("fn main") == std::string::npos);
}

TEST_CASE("keel run and keel test refuse a freestanding package (keel-build(1) TARGETS)") {
    std::filesystem::remove_all("pfree");
    write("pfree/keel.toml", "[package]\nname = \"k\"\nversion = \"0.1.0\"\n[build]\ntarget = "
                             "\"freestanding-x86_64\"\n");
    write("pfree/src/main.kl", "@export(\"kmain\")\nfn kmain() {\n}\n");
    for (const std::string_view cmd : {"run", "test"}) {
        const Result r = invoke({"-C", "pfree", cmd});
        CHECK(r.code == 2);
        CHECK(r.err == "keel: `keel " + std::string(cmd) +
                           "` needs a native target, not `freestanding-x86_64`: build it with "
                           "`keel build`\n");
    }
    CHECK(invoke({"-C", "pfree", "build", "-q"}).code == 0);
    CHECK(std::filesystem::exists("pfree/.keel/build/k.o"));
}

TEST_CASE("finding the package: the nearest keel.toml up, or the directory given") {
    std::filesystem::remove_all("pf");
    write("pf/outer/keel.toml", "[package]\nname = \"outer\"\nversion = \"0.1.0\"\n");
    write("pf/outer/src/main.kl", "use std.io\nfn main() {\n    io.println(\"outer\")\n}\n");
    write("pf/outer/inner/keel.toml", "[package]\nname = \"inner\"\nversion = \"0.1.0\"\n");
    write("pf/outer/inner/src/main.kl", "use std.io\nfn main() {\n    io.println(\"inner\")\n}\n");
    write("pf/outer/inner/src/deep/x.txt", "");
    CHECK(invoke({"-C", "pf/outer/inner/src/deep", "run"}).out == "inner\n"); // the nearest
    CHECK(invoke({"-C", "pf/outer/src", "run"}).out == "outer\n");
    CHECK(invoke({"-C", "pf", "run", "outer/inner"}).out == "inner\n");
    // a directory without keel.toml: D0003 naming it; a file is still checked alone
    const Result none = invoke({"-C", "pf", "check", "outer/src"});
    CHECK(none.code == 2);
    CHECK(none.out.find("error[D0003]: no keel.toml in `outer/src`") != std::string::npos);
    CHECK(invoke({"-C", "pf/outer", "run", "src/main.kl"}).out == "outer\n");
    // a package with neither source file
    write("pf/empty/keel.toml", "[package]\nname = \"empty\"\nversion = \"0.1.0\"\n");
    CHECK(invoke({"-C", "pf/empty", "check"}).err ==
          "keel: package `empty` has no `src/main.kl` or `src/lib.kl`\n");
    // a package takes no second path; keel run passes the words after `--`
    CHECK(invoke({"-C", "pf/outer", "check", "--", "x"}).err ==
          "keel: `keel check` takes one file or package until modules can span files (KEEL-025)\n");
}

TEST_CASE("a broken keel.toml stops the command with D0001 or D0002 at its place, exit 2") {
    std::filesystem::remove_all("pb");
    write("pb/keel.toml", "[package]\nname = \"b\"\nversion = \"0.1.0\"\n[build]\noptt = 2\n");
    write("pb/src/main.kl", "fn main() {}\n");
    const Result r = invoke({"-C", "pb", "build"});
    CHECK(r.code == 2);
    CHECK(r.out == "error[D0002]: unknown key `optt` in [build]\n"
                   " --> keel.toml:5:1\n"
                   "  |\n"
                   "5 | optt = 2\n"
                   "  | ^^^^\n"
                   "  = help: did you mean `opt`?\n"
                   "\n"
                   "1 error\n");
    CHECK(!std::filesystem::exists("pb/.keel")); // no source was read, nothing was built
    const Result j = invoke({"-C", "pb/src", "--diag=json", "check"});
    CHECK(j.code == 2);
    CHECK(j.out.find("\"code\":\"D0002\",\"severity\":\"error\",\"message\":\"unknown key `optt` "
                     "in [build]\",\"file\":\"../keel.toml\",\"line\":5,\"col\":1") !=
          std::string::npos);
}

TEST_CASE("keel.toml's settings apply, and the command line wins (keel-build(1))") {
    std::filesystem::remove_all("ps");
    write("ps/keel.toml", "[package]\nname = \"s\"\nversion = \"0.1.0\"\n[build]\ncc = \"false\"\n"
                          "opt = 3\n[proof]\ntimeout_ms = 1234\njobs = 1\n");
    write("ps/src/main.kl", "fn main() {}\nfn inc(x: u8) -> u8 { x + 1 }\n");
    // build.cc and build.opt: `false` is called, as `false -std=c11 -O3 ...`
    const Result cc = invoke({"-C", "ps", "build"});
    CHECK(cc.code == 1); // inc's overflow is not proven: nothing is compiled
    write("ps/src/main.kl", "fn main() {}\n");
    const Result built = invoke({"-C", "ps", "build"});
    CHECK(built.code == 4);
    CHECK(built.out.find("command: false -std=c11 -O3 ") != std::string::npos);
    CHECK(invoke({"-C", "ps", "build", "--release"}).out.find("command: false -std=c11 -O3 ") !=
          std::string::npos); // opt is for every build
    // proof.timeout_ms is the default timeout; --timeout overrides it
    write("ps/src/main.kl", "fn inc(x: u8) -> u8 { x + 1 }\n");
    std::filesystem::remove_all("ps/q");
    CHECK(invoke({"-C", "ps", "prove", "--smt-out", "q"}).code == 1);
    CHECK(slurp("ps/q/0001-inc-V0003.smt2").find("(set-option :timeout 1234)") !=
          std::string::npos);
    std::filesystem::remove_all("ps/q");
    CHECK(invoke({"-C", "ps", "prove", "--timeout=99", "--smt-out", "q"}).code == 1);
    CHECK(slurp("ps/q/0001-inc-V0003.smt2").find("(set-option :timeout 99)") != std::string::npos);
    // proof.jobs is the worker count; -j overrides it
    CHECK(invoke({"-C", "ps", "prove", "--timings"})
              .err.starts_with(
                  "timings: 1 obligation, ")); // (inc's overflow fails: solved, so timed)
    CHECK(invoke({"-C", "ps", "prove", "--timings"}).err.find(" on 1 worker, ") !=
          std::string::npos);
    CHECK(invoke({"-C", "ps", "prove", "--timings", "-j2"}).err.find(" on 2 workers, ") !=
          std::string::npos);
    // a file given alone reads no keel.toml: the default timeout
    std::filesystem::remove_all("ps/q");
    CHECK(invoke({"-C", "ps", "prove", "--smt-out", "q", "src/main.kl"}).code == 1);
    CHECK(slurp("ps/q/0001-inc-V0003.smt2").find("(set-option :timeout 2000)") !=
          std::string::npos);
}

// ---- keel prove --stability and --cross (keel-prove(1), KEEL-043), with fake solvers

namespace {

// A solver that answers what `answer` says, by the query's seed; z3 underneath for the models.
struct Scripted final : keel::smt::ISolver {
    std::string who;
    std::function<std::optional<keel::smt::SolverResult>(const keel::smt::Limits&)> answer;
    std::unique_ptr<keel::smt::ISolver> z3 = keel::smt::make_z3_solver();
    [[nodiscard]] std::string name() const override { return who; }
    [[nodiscard]] std::string version() const override { return "9.9"; }
    [[nodiscard]] keel::smt::SolverResult check(const keel::logic::Query& q,
                                                const keel::smt::Limits& l) override {
        if (auto r = answer(l)) {
            return *r;
        }
        return z3->check(q, l);
    }
};

keel::driver::SolverFactory
scripted(std::string who,
         std::function<std::optional<keel::smt::SolverResult>(const keel::smt::Limits&)> answer) {
    return [who = std::move(who), answer = std::move(answer)] {
        auto s = std::make_unique<Scripted>();
        s->who = who;
        s->answer = answer;
        return s;
    };
}

keel::smt::SolverResult answered(keel::smt::Verdict v, std::string reason = "") {
    keel::smt::SolverResult r;
    r.verdict = v;
    r.reason = std::move(reason);
    return r;
}

struct Proved {
    int code;
    std::string out;
    std::string err;
};

// keel prove on a one-obligation program, `add` proven (as z3 does), with `tools`' solvers.
Proved prove_add(keel::driver::Toolchain& tools, std::vector<std::string_view> extra) {
    const std::filesystem::path file = std::filesystem::temp_directory_path() /
                                       ("keel-drv-cross-" + std::to_string(::getpid()) + ".kl");
    std::ofstream(file) << "fn add(a: u32, b: u32) -> u32\n"
                           "    requires a <= 100 && b <= 100\n"
                           "= a + b\n";
    std::vector<std::string_view> args{"prove", "--color=never"};
    args.insert(args.end(), extra.begin(), extra.end());
    const std::string path = file.string();
    args.push_back(path);
    std::ostringstream out;
    std::ostringstream err;
    const int code = keel::driver::run(args, {.out = &out, .err = &err}, tools);
    std::filesystem::remove(file);
    return {code, out.str(), err.str()};
}

} // namespace

TEST_CASE("keel prove --stability: W0100 names the seeds, and the exit is the first run's") {
    keel::driver::Toolchain tools;
    std::atomic<int> checks{0};
    tools.solver = scripted("z3", [&](const keel::smt::Limits& l) {
        checks.fetch_add(1);
        if (l.seed == 2) {
            return std::optional(answered(keel::smt::Verdict::Unknown, "timeout"));
        }
        if (l.seed == 4) {
            return std::optional(answered(keel::smt::Verdict::Unknown, "incomplete"));
        }
        return std::optional<keel::smt::SolverResult>{};
    });
    const Proved r = prove_add(tools, {"--stability", "5", "--no-cache"});
    CHECK(r.code == 0); // a warning: seed 0 proved it
    CHECK(checks.load() == 6);
    CHECK(r.out.find("warning[W0100]: flaky proof") != std::string::npos);
    CHECK(r.out.find("proven under 4 of 6 seeds") != std::string::npos);
    CHECK(r.out.find("= note: proven under seeds 0, 1, 3, 5; not proven under 2 (timeout), "
                     "4 (unknown)") != std::string::npos);

    keel::driver::Toolchain steady; // the same verdict under every seed: no warning
    const Proved s = prove_add(steady, {"--stability=3"});
    CHECK(s.code == 0);
    CHECK(s.out == "proved 1 obligation\n");

    for (const std::string_view bad : {"0", "65", "x"}) {
        const Proved b = prove_add(steady, {"--stability", bad});
        CHECK(b.code == 2);
        CHECK(b.err == "keel: `--stability` takes a number of seeds, 1 to 64, not `" +
                           std::string(bad) + "`\n");
    }
}

TEST_CASE("keel prove --cross: agreement is a summary line, a disagreement exit 3") {
    keel::driver::Toolchain tools;
    std::function<std::optional<keel::smt::SolverResult>(const keel::smt::Limits&)> other =
        [](const keel::smt::Limits&) { return std::optional<keel::smt::SolverResult>{}; };
    tools.solver_named = [&](std::string_view name) -> std::optional<keel::driver::NamedSolver> {
        if (name != "cvc5") {
            return keel::driver::builtin_solver(name);
        }
        return keel::driver::NamedSolver{
            .make = scripted("cvc5", [&](const keel::smt::Limits& l) { return other(l); }),
            .id = "cvc5 9.9"};
    };
    const Proved agree = prove_add(tools, {"--cross", "cvc5"});
    CHECK(agree.code == 0);
    CHECK(agree.err ==
          "cross-checked 1 obligation with cvc5 9.9: 1 agree, 0 undecided by cvc5, 0 undecided by "
          "z3\n");

    other = [](const keel::smt::Limits&) {
        return std::optional(answered(keel::smt::Verdict::Unknown, "timeout"));
    };
    const Proved undecided = prove_add(tools, {"--cross=cvc5"});
    CHECK(undecided.code == 0);
    CHECK(undecided.err.find(": 0 agree, 1 undecided by cvc5, 0 undecided by z3") !=
          std::string::npos);

    other = [](const keel::smt::Limits&) {
        auto r = answered(keel::smt::Verdict::Invalid);
        r.model = keel::logic::Assignment{};
        return std::optional(r);
    };
    const Proved wrong = prove_add(tools, {"--cross", "cvc5"});
    CHECK(wrong.code == 3);
    CHECK(
        wrong.err.starts_with("keel: internal compiler error: z3 and cvc5 disagree on V0003 at "));
    CHECK(wrong.err.find(".kl:3:3\nz3: proven; cvc5: refuted\n") != std::string::npos);
    CHECK(wrong.err.find("(check-sat)") != std::string::npos); // the query, to replay
    CHECK(wrong.err.ends_with("This is a bug in keel, not in your program; please report it with "
                              "the input.\n"));

    keel::driver::Toolchain without; // a keel built without cvc5
    without.solver_named = [](std::string_view) { return std::nullopt; };
    const Proved refused = prove_add(without, {"--cross", "cvc5"});
    CHECK(refused.code == 2);
    CHECK(refused.err == "keel: `--cross cvc5`: this keel is built without cvc5 (`keel --version` "
                         "names the solvers it has)\n");
    CHECK(prove_add(tools, {"--cross", "z3"}).err ==
          "keel: `--cross z3` is keel's own solver here: cross-check with the other one\n");
    CHECK(prove_add(tools, {"--cross", "yices"}).code == 2);
}

namespace {

// What the erase pass finds wrong in a file run through it unproven: the internal errors of a
// pipeline that did not complete, or nothing.
std::string erase_problems(std::string_view name) {
    const std::filesystem::path file =
        std::filesystem::path(KEEL_SOURCE_DIR) / "tests/regress/own" / name;
    const auto project = keel::driver::find_project(file);
    if (!std::holds_alternative<keel::driver::Project>(project)) {
        return "not a project";
    }
    keel::driver::CompilerContext ctx;
    std::string why;
    if (!keel::driver::load_project(
            std::get<keel::driver::Project>(project),
            [](const std::filesystem::path&) -> const std::string* { return nullptr; }, ctx, why)) {
        return why;
    }
    keel::driver::Pipeline p = keel::driver::front_end_pipeline();
    p.add(keel::driver::make_erase_pass());
    if (p.run(ctx, keel::driver::Stage::Erase) == keel::driver::PipelineResult::Completed) {
        return "";
    }
    std::string errors = "did not complete\n";
    for (const std::string& e : ctx.internal_errors) {
        errors += e + "\n";
    }
    return errors;
}

} // namespace

TEST_CASE("erase: the must-pass ownership cases elaborate with each value dropped exactly once") {
    // keel build's drop checker (assertion builds, KEEL-073) runs after the proofs, and these
    // cases are keel check tests that do not prove: run them through erasure unproven, so the
    // checker sees every pattern they hold (BUG-0066, BUG-0068). A release build has no checker.
    for (const std::string_view name :
         {"borrows-ok.kl", "drops-ok.kl", "moves-ok.kl", "moves-refill-ok.kl"}) {
        const std::string problems = erase_problems(name);
        CHECK_MESSAGE(problems.empty(), name, ":\n", problems);
    }
}
