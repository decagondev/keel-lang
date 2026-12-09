// keel/driver.h: the public interface of keel_driver, and the only header other libraries may
// include. Responsibility: Pass pipeline, CLI, keel.toml; the composition root (only place naming
// concrete types). Design: docs/architecture/10-driver.md · Implemented by: KEEL-050, KEEL-051
#pragma once

#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/hir.h"
#include "keel/lex.h"
#include "keel/proof.h"
#include "keel/resolve.h"
#include "keel/smt.h"
#include "keel/support.h"
#include "keel/types.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace keel::driver {

// Exit codes (keel(1) EXIT STATUS). Stable: scripts and agents depend on them.
enum class ExitCode : std::uint8_t {
    Success = 0,
    SourceErrors = 1,  // L P N T O V diagnostics
    BadInvocation = 2, // the command line, or the project (D codes)
    InternalError = 3, // a compiler bug
    CcFailed = 4,      // the C compiler rejected generated code (a compiler bug)
};

// One row of keel(1)'s command table.
struct Command {
    std::string_view name;
    std::string_view summary; // as in keel(1) DESCRIPTION
    std::string_view wave;    // the page's **Available** line: when it arrives
    bool implemented = false;
};
[[nodiscard]] std::span<const Command> commands() noexcept;

[[nodiscard]] std::string_view version() noexcept; // "0.0.0": the project version

// ---- The pass pipeline (docs/architecture/10-driver.md section 2, KEEL-051)

// The compiler's stages, in order. `--stop-after` names one; every pass belongs to one.
enum class Stage : std::uint8_t { Lex, Parse, Resolve, Types, Lower, Own, Prove, Erase, Codegen };

struct PassTiming {
    std::string_view pass;
    std::chrono::nanoseconds took{};
};

// Everything one compilation knows. Passes read what earlier passes left and add their own part.
// Owned by the driver for one run; nothing in it outlives the command.
struct CompilerContext {
    SourceMap sources;
    Interner names;
    CollectingSink diags;
    Arena arena;
    FileId file; // the root file: the one given, or the package's src/main.kl or src/lib.kl

    // KEEL-025: every module of the package, the root first (its name is empty); one for a file.
    struct Unit {
        std::string name; // `net.ipv4`
        FileId file;
        std::vector<lex::Token> tokens;
        const ast::Module* module = nullptr;
    };
    std::vector<Unit> units;

    std::vector<lex::Token> tokens;                // Lex: the root's (for --dump-tokens)
    const ast::Module* module = nullptr;           // Parse: every module's items, as one
    std::optional<resolve::Resolution> resolution; // Resolve
    std::optional<types::Typing> typing;           // Types (its TypeTable moves into `hir`)
    std::optional<hir::Module> hir;                // Lower: validated

    std::size_t proven = 0; // Prove: obligations proven (failures are in diags)
    std::unique_ptr<vc::Obligations> obligations; // Prove: every obligation, in order
    proof::Report report;                         // Prove: what happened to each
    std::optional<hir::Module> exec;              // Erase: the exec program, checked for residue
    std::string c_source;                         // Codegen: one C translation unit
    bool has_main = false;                        // Codegen: there is a `fn main()` to run

    std::vector<std::string> internal_errors; // what an InternalError pass found
    std::vector<PassTiming> timings;          // one per pass that ran, in order
};

enum class PassResult : std::uint8_t {
    Ok,            // diagnostics, if any, are in ctx.diags
    InternalError, // a compiler bug: ctx.internal_errors says what; nothing after runs
};

// One stage of compilation, with one job (single responsibility).
class Pass {
  public:
    Pass() = default;
    Pass(const Pass&) = delete;
    Pass& operator=(const Pass&) = delete;
    Pass(Pass&&) = delete;
    Pass& operator=(Pass&&) = delete;
    virtual ~Pass() = default;

    [[nodiscard]] virtual std::string_view name() const = 0;
    [[nodiscard]] virtual Stage stage() const = 0;
    // The error barrier: a pass that needs a program with no errors does not run after one.
    // Front-end passes recover from earlier errors, so they say false and always run.
    [[nodiscard]] virtual bool needs_clean_input() const { return false; }
    [[nodiscard]] virtual PassResult run(CompilerContext& ctx) = 0;
};

enum class PipelineResult : std::uint8_t {
    Completed,     // every pass up to the stop ran
    Barrier,       // stopped before a pass that needs a program with no errors
    InternalError, // a pass reported a compiler bug
};

class Pipeline {
  public:
    void add(std::unique_ptr<Pass> pass);
    // Runs the passes in order, up to and including those of `stop_after`, recording each one's
    // time in ctx.timings. Stops at the error barrier and at an internal error.
    [[nodiscard]] PipelineResult run(CompilerContext& ctx, Stage stop_after) const;
    [[nodiscard]] std::size_t size() const noexcept { return passes_.size(); }

  private:
    std::vector<std::unique_ptr<Pass>> passes_;
};

// The standard pass of a stage: lex, parse, resolve, types, lower (with the HIR validator).
[[nodiscard]] std::unique_ptr<Pass> make_pass(Stage stage);
// All five, in order: what `keel check` runs.
[[nodiscard]] Pipeline front_end_pipeline();

using SolverFactory = std::function<std::unique_ptr<smt::ISolver>()>;

// Generates the obligations of the validated HIR and proves them with a solver from `solver`;
// every obligation not proven is a V diagnostic (keel-prove(1)). Needs a program with no errors.
// keel lsp (keel-lsp(1), KEEL-093): with `own_only`, std's own functions are not proven again on
// every edit: they depend on keel alone, which `keel prove` and keel's tests prove. Instances of
// std's generic functions at the program's types are, as is everything else.
[[nodiscard]] std::unique_ptr<Pass>
make_prove_pass(SolverFactory solver, const proof::Options& options, bool own_only = false);

// The ownership pass; with borrows false (tests only) it skips the borrow checker, so that the
// aliasing validator of assertion builds (KEEL-075) alone judges the program.
[[nodiscard]] std::unique_ptr<Pass> make_own_pass(bool borrows);

// Erases ghost and spec code from the proven HIR (keel::erase); residue is an internal error.
[[nodiscard]] std::unique_ptr<Pass> make_erase_pass(bool paranoid = false, bool tests = false);
// Emits C for the exec program; a construct the backend cannot emit is an internal error.
[[nodiscard]] std::unique_ptr<Pass>
make_codegen_pass(std::string module, std::string source_path, bool paranoid = false,
                  std::optional<std::string> tests = std::nullopt, bool freestanding = false);

// A solver by name (keel.toml(5) proof.solver, keel-prove(1) --cross, KEEL-043): how to make one,
// and its id in proof-cache keys ("cvc5 1.3.1").
struct NamedSolver {
    SolverFactory make;
    std::string id;
};
// The solvers this keel is built with: z3, and cvc5 when it is (cmake/KeelCvc5.cmake). Nothing for
// any other name.
[[nodiscard]] std::optional<NamedSolver> builtin_solver(std::string_view name);

// What the driver is built from. main.cpp, the composition root, fills it with the concrete
// implementations (solver, cache and back end join it in later tickets); tests fill it with fakes.
struct Toolchain {
    std::function<Pipeline()> check_pipeline = front_end_pipeline;
    SolverFactory solver = smt::make_z3_solver; // what `keel prove` proves with
    // The solver's name and version, in every proof-cache key: known without making a solver, so
    // a run the cache answers whole makes none (KEEL-038).
    std::function<std::string()> solver_id = [] { return "z3 " + smt::z3_version(); };
    // keel.toml's proof.solver and keel prove --cross: a solver by name, z3 or cvc5.
    std::function<std::optional<NamedSolver>(std::string_view)> solver_named = builtin_solver;
    // keel lsp (keel-lsp(1)): the server, which lives above the driver (keel_lsp), so main.cpp
    // supplies it. It reads `in` and writes `out`, and returns the exit code. Unset: not built in.
    // `= {}` for GCC's -Wmissing-field-initializers, which designated initializers would trip.
    // NOLINTNEXTLINE(readability-redundant-member-init)
    std::function<int(std::istream& in, std::ostream& out, const Toolchain& tools)> lsp = {};
};

// ---- Projects: what keel lsp compiles (keel-lsp(1) What it compiles, KEEL-102)

// A package, or a file alone. Paths are absolute.
struct Project {
    std::filesystem::path root;   // the package's directory; for a file alone, the file
    std::filesystem::path source; // the root module: src/main.kl or src/lib.kl, or the file
    bool package = false;
    proof::Options proof; // keel.toml's proof.timeout_ms and proof.jobs; the defaults otherwise
    std::string solver = "z3"; // keel.toml's proof.solver (KEEL-043)
};

// The project `file` (absolute) belongs to: the package of the nearest keel.toml at or above its
// directory, when the file is under that package's src/; else the file alone. A keel.toml with a
// mistake, or a package with no root module, is that diagnostic instead (no span: its message
// names the place).
[[nodiscard]] std::variant<Project, Diagnostic> find_project(const std::filesystem::path& file);

// The text of an open file, by absolute path; null for a file the editor does not hold.
using OpenText = std::function<const std::string*(const std::filesystem::path&)>;

// Fills an empty `ctx` with the project's modules as keel check reads them, the root first, each
// registered in ctx.sources under its absolute path: from `open` where it has the text, else from
// disk. False, with `why` saying what, when a file cannot be read or is not a module.
[[nodiscard]] bool load_project(const Project& project, const OpenText& open, CompilerContext& ctx,
                                std::string& why);

// The solver id in keel prove's proof-cache keys: this keel's version and the solver's, so a
// cache written by one keel is trusted by no other (KEEL-038). keel lsp keys its proofs alike.
[[nodiscard]] std::string cache_solver_id(const Toolchain& tools);

// keel.toml(5) proof.solver (KEEL-043): the solver to prove with, and its proof-cache id as
// cache_solver_id gives it. "z3" is the Toolchain's own solver (a fake one, in tests).
[[nodiscard]] NamedSolver solver_for(std::string_view name, const Toolchain& tools);

// ---- The command line

// Where `run` writes, and what it knows of the terminal (main.cpp asks the OS). Not owned.
struct Io {
    std::istream* in = nullptr; // keel lsp reads its requests here
    std::ostream* out = nullptr;
    std::ostream* err = nullptr;
    bool out_is_terminal = false; // --color=auto colours only then
    bool no_color = false;        // NO_COLOR is set and not empty
};

// The whole of `keel <args>` (args without the program name). Returns the exit code.
[[nodiscard]] int run(std::span<const std::string_view> args, Io io, const Toolchain& tools);
[[nodiscard]] inline int run(std::span<const std::string_view> args, Io io) {
    return run(args, io, Toolchain{});
}

// Makes a failed KEEL_ASSERT an internal compiler error: report on stderr, exit 3 (keel(1)).
void install_internal_error_handler() noexcept;

} // namespace keel::driver
