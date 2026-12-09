// The pass pipeline (docs/architecture/10-driver.md section 2): the Pipeline runner with its error
// barrier, and the front-end passes `keel check` runs. Each pass is one class with one job.
#include "keel/cgen.h"
#include "keel/driver.h"
#include "keel/erase.h"
#include "keel/own.h"
#include "keel/parse.h"
#include "keel/vc.h"
#include "std_sources.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace keel::driver {

void Pipeline::add(std::unique_ptr<Pass> pass) {
    KEEL_ASSERT(passes_.empty() || passes_.back()->stage() <= pass->stage(),
                "passes are added in stage order");
    passes_.push_back(std::move(pass));
}

PipelineResult Pipeline::run(CompilerContext& ctx, Stage stop_after) const {
    for (const std::unique_ptr<Pass>& pass : passes_) {
        if (pass->stage() > stop_after) {
            break;
        }
        if (pass->needs_clean_input() && ctx.diags.error_count() != 0) {
            return PipelineResult::Barrier;
        }
        const auto start = std::chrono::steady_clock::now();
        const PassResult result = pass->run(ctx);
        ctx.timings.push_back({pass->name(), std::chrono::steady_clock::now() - start});
        if (result == PassResult::InternalError) {
            return PipelineResult::InternalError;
        }
    }
    return PipelineResult::Completed;
}

namespace {

// A pass whose input an earlier pass should have left: a pipeline built in the wrong order.
PassResult missing(CompilerContext& ctx, std::string_view pass, std::string_view input) {
    ctx.internal_errors.push_back("the " + std::string(pass) + " pass ran without " +
                                  std::string(input));
    return PassResult::InternalError;
}

class LexPass final : public Pass {
  public:
    [[nodiscard]] std::string_view name() const override { return "lex"; }
    [[nodiscard]] Stage stage() const override { return Stage::Lex; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (ctx.units.empty()) { // one file
            ctx.units.push_back({"", ctx.file, {}, nullptr});
        }
        for (CompilerContext::Unit& u : ctx.units) {
            u.tokens = lex::lex(u.file, ctx.sources.text(u.file), ctx.names, ctx.diags);
        }
        ctx.tokens = ctx.units.front().tokens;
        return PassResult::Ok;
    }
};

// Each `use std.x` of a module whose source is embedded (std/x.kl): that module joins the
// program, lexed here, once (KEEL-096). std.io stays W1's built-in.
void std_imports(CompilerContext& ctx, const ast::Module& m) {
    for (const ast::Item* it : m.items) {
        if (it->kind != ast::ItemKind::Use) {
            continue;
        }
        const auto& u = ast::as<ast::UseItem>(*it);
        if (u.path.size() < 2 || ctx.names.str(u.path[0].name) != "std") {
            continue;
        }
        std::string name;
        for (const ast::Ident& seg : u.path) {
            name += (name.empty() ? "" : ".") + std::string(ctx.names.str(seg.name));
        }
        const auto loaded =
            std::any_of(ctx.units.begin(), ctx.units.end(),
                        [&](const CompilerContext::Unit& x) { return x.name == name; });
        if (loaded) {
            continue;
        }
        for (const StdSource& s : std_sources()) {
            if (s.module == name) {
                const FileId file = ctx.sources.add(std::string(s.path), std::string(s.text));
                ctx.units.push_back({name, file,
                                     lex::lex(file, ctx.sources.text(file), ctx.names, ctx.diags),
                                     nullptr});
            }
        }
    }
}

// The prelude's modules written in Keel (keel-modules(7) PRELUDE): every program has them, as it
// has Option and Result (KEEL-090).
void prelude(CompilerContext& ctx) {
    for (const std::string_view name : {"std.core", "std.option", "std.result"}) {
        const bool loaded =
            std::any_of(ctx.units.begin(), ctx.units.end(),
                        [&](const CompilerContext::Unit& x) { return x.name == name; });
        for (const StdSource& s : std_sources()) {
            if (s.module == name && !loaded) {
                const FileId file = ctx.sources.add(std::string(s.path), std::string(s.text));
                ctx.units.push_back({std::string(name), file,
                                     lex::lex(file, ctx.sources.text(file), ctx.names, ctx.diags),
                                     nullptr});
            }
        }
    }
}

class ParsePass final : public Pass {
  public:
    [[nodiscard]] std::string_view name() const override { return "parse"; }
    [[nodiscard]] Stage stage() const override { return Stage::Parse; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        std::vector<const ast::Item*> items;
        prelude(ctx);
        for (std::size_t i = 0; i < ctx.units.size(); ++i) { // grows as std modules are found
            CompilerContext::Unit& u = ctx.units[i];
            u.module = &parse::parse(u.file, u.tokens, ctx.names, ctx.arena, ctx.diags);
            items.insert(items.end(), u.module->items.begin(), u.module->items.end());
            std_imports(ctx, *ctx.units[i].module);
        }
        if (ctx.units.size() == 1) {
            ctx.module = ctx.units.front().module;
            return PassResult::Ok;
        }
        // The program: every module's items, for the passes after resolution (KEEL-025)
        auto* program = ctx.arena.make<ast::Module>();
        *program = *ctx.units.front().module;
        const std::span<const ast::Item*> all =
            ctx.arena.make_array<const ast::Item*>(items.size());
        std::copy(items.begin(), items.end(), all.begin());
        program->items = all;
        ctx.module = program;
        return PassResult::Ok;
    }
};

class ResolvePass final : public Pass {
  public:
    [[nodiscard]] std::string_view name() const override { return "resolve"; }
    [[nodiscard]] Stage stage() const override { return Stage::Resolve; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (ctx.module == nullptr) {
            return missing(ctx, name(), "a parsed module");
        }
        std::vector<resolve::Unit> units;
        units.reserve(ctx.units.size());
        for (const CompilerContext::Unit& u : ctx.units) {
            units.push_back({u.name, u.module});
        }
        ctx.resolution = resolve::resolve(units, ctx.names, ctx.diags);
        return PassResult::Ok;
    }
};

class TypeCheckPass final : public Pass {
  public:
    [[nodiscard]] std::string_view name() const override { return "types"; }
    [[nodiscard]] Stage stage() const override { return Stage::Types; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (ctx.module == nullptr || !ctx.resolution) {
            return missing(ctx, name(), "a resolved module");
        }
        ctx.typing = types::check(*ctx.module, *ctx.resolution, ctx.names, ctx.diags);
        return PassResult::Ok;
    }
};

// Lowers to HIR and has the independent validator check it. A validator problem is a compiler bug.
class LowerPass final : public Pass {
  public:
    [[nodiscard]] std::string_view name() const override { return "lower"; }
    [[nodiscard]] Stage stage() const override { return Stage::Lower; }
    [[nodiscard]] bool needs_clean_input() const override { return true; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (ctx.module == nullptr || !ctx.resolution || !ctx.typing) {
            return missing(ctx, name(), "a type-checked module");
        }
        const std::size_t errors = ctx.diags.error_count();
        hir::Module lowered =
            types::lower(*ctx.module, *ctx.resolution, ctx.names, *ctx.typing, &ctx.diags);
        if (ctx.diags.error_count() != errors) {
            return PassResult::Ok; // a generic instantiated without end: nothing after runs
        }
        std::vector<std::string> problems = hir::validate(lowered);
        if (!problems.empty()) {
            ctx.internal_errors.emplace_back("the HIR validator rejected the lowered program");
            for (std::string& p : problems) {
                ctx.internal_errors.push_back(std::move(p));
            }
            return PassResult::InternalError;
        }
        ctx.hir = std::move(lowered);
        return PassResult::Ok;
    }
};

// keel-ownership(7) (KEEL-070, KEEL-071): lowers the exec code to KIR, has its validator check it
// (a problem is a compiler bug), then reports what moves wrongly (O codes).
std::string where(const CompilerContext& ctx, Span at) {
    if (!at.file.valid()) {
        return "?";
    }
    const LineCol lc = ctx.sources.line_col(at.file, at.lo);
    return std::string(ctx.sources.path(at.file)) + ":" + std::to_string(lc.line) + ":" +
           std::to_string(lc.col);
}

class OwnPass final : public Pass {
  public:
    explicit OwnPass(bool borrows = true) : borrows_(borrows) {}
    [[nodiscard]] std::string_view name() const override { return "own"; }
    [[nodiscard]] Stage stage() const override { return Stage::Own; }
    [[nodiscard]] bool needs_clean_input() const override { return true; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (!ctx.hir) {
            return missing(ctx, name(), "a validated HIR module");
        }
        const own::Program kir = own::lower(*ctx.hir);
        std::vector<std::string> problems = own::validate(kir, *ctx.hir);
        if (!problems.empty()) {
            ctx.internal_errors.emplace_back("the KIR validator rejected the lowered program");
            for (std::string& p : problems) {
                ctx.internal_errors.push_back(std::move(p));
            }
            return PassResult::InternalError;
        }
        const std::size_t errors = ctx.diags.error_count();
        own::check_moves(kir, *ctx.hir, ctx.names, ctx.diags);
        if (borrows_) {
            own::check_borrows(kir, *ctx.hir, ctx.names, ctx.diags);
        }
        // KEEL-075: in assertion builds, a second checker must agree with every program the
        // borrow checker accepts; a disagreement is a checker bug.
        if (KEEL_ASSERTIONS && ctx.diags.error_count() == errors) {
            const std::vector<own::AliasProblem> found = own::check_aliasing(kir, *ctx.hir);
            if (!found.empty()) {
                ctx.internal_errors.emplace_back(
                    "the aliasing validator disagrees with the borrow checker");
                for (const own::AliasProblem& p : found) {
                    ctx.internal_errors.push_back(
                        where(ctx, p.at) + ": " + p.what + " (loan at " + where(ctx, p.loan) +
                        ") in fn " +
                        (p.function != nullptr ? std::string(ctx.names.str(p.function->name))
                                               : std::string("?")));
                }
                return PassResult::InternalError;
            }
        }
        return PassResult::Ok;
    }

  private:
    bool borrows_; // false only in tests: the validator alone judges
};

class ProvePass final : public Pass {
  public:
    ProvePass(SolverFactory solver, proof::Options options, bool own_only)
        : solver_(std::move(solver)), options_(std::move(options)), own_only_(own_only) {}
    [[nodiscard]] std::string_view name() const override { return "prove"; }
    [[nodiscard]] Stage stage() const override { return Stage::Prove; }
    [[nodiscard]] bool needs_clean_input() const override { return true; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (!ctx.hir) {
            return missing(ctx, name(), "a validated HIR module");
        }
        const hir::Module& m = *ctx.hir;
        ctx.obligations = vc::generate(m, ctx.names, [&](const hir::Function& f) {
            // std's own non-generic functions depend on keel alone (keel-lsp(1))
            return !own_only_ || !f.instance.empty() || f.module >= m.modules.size() ||
                   !m.modules[f.module].starts_with("std.");
        });
        const auto& obligations = ctx.obligations;

        proof::Report report = proof::prove(*obligations, solver_, *ctx.hir, options_);
        if (report.cross && !report.cross->disagreements.empty()) {
            disagree(ctx, *report.cross, obligations->items);
            return PassResult::InternalError;
        }
        for (Diagnostic& d : report.diagnostics) {
            ctx.diags.report(std::move(d));
        }
        ctx.proven = report.proven;
        ctx.report = std::move(report);
        return PassResult::Ok;
    }

  private:
    // keel-prove(1) CROSS-CHECKING: one solver proved what the other refuted, so a solver, or
    // keel's translation, is wrong. Each disagreement, with its query to replay.
    static void disagree(CompilerContext& ctx, const proof::CrossCheck& x,
                         const std::vector<vc::Obligation>& items) {
        for (const proof::Disagreement& d : x.disagreements) {
            const vc::Obligation& o = items[d.obligation];
            std::string at(ctx.sources.path(o.span.file.valid() ? o.span.file : ctx.file));
            if (o.span.file.valid()) {
                const auto lc = ctx.sources.line_col(o.span.file, o.span.lo);
                at += ":" + std::to_string(lc.line) + ":" + std::to_string(lc.col);
            }
            ctx.internal_errors.push_back(x.first + " and " + x.second + " disagree on " +
                                          std::string(code_name(proof::code_for(o.kind))) + " at " +
                                          at);
            ctx.internal_errors.push_back(x.first + ": " + d.first + "; " + x.second + ": " +
                                          d.second);
            std::string script = logic::to_smtlib(o.query);
            while (!script.empty() && script.back() == '\n') {
                script.pop_back();
            }
            ctx.internal_errors.push_back(std::move(script));
        }
    }

    SolverFactory solver_;
    proof::Options options_;
    bool own_only_ = false;
};

class ErasePass final : public Pass {
  public:
    ErasePass(bool paranoid, bool tests) : options_{.paranoid = paranoid, .tests = tests} {}
    [[nodiscard]] std::string_view name() const override { return "erase"; }
    [[nodiscard]] Stage stage() const override { return Stage::Erase; }
    [[nodiscard]] bool needs_clean_input() const override { return true; } // only proven code
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (!ctx.hir) {
            return missing(ctx, name(), "a validated HIR module");
        }
        hir::Module exec = erase::erase(*ctx.hir, options_);
        std::vector<std::string> problems = erase::residue(exec, options_);
        own::elaborate_drops(exec); // keel-ownership(7) DROP (KEEL-073)
        for (std::string& p : hir::validate(exec)) {
            problems.push_back(std::move(p));
        }
        // KEEL-073: in assertion builds, an independent checker must find every value of the
        // elaborated program dropped or moved exactly once; a disagreement is an elaborator bug.
        if (KEEL_ASSERTIONS && problems.empty()) {
            const own::Program kir = own::lower(exec);
            for (std::string& p : own::validate(kir, exec)) {
                problems.push_back("elaborated KIR: " + std::move(p));
            }
            for (std::string& p : own::check_drops(kir, exec, ctx.names)) {
                problems.push_back("drops: " + std::move(p));
            }
        }
        if (!problems.empty()) {
            ctx.internal_errors.emplace_back(
                "erasure or drop elaboration left ghost or spec code, invalid HIR or bad drops");
            for (std::string& p : problems) {
                ctx.internal_errors.push_back(std::move(p));
            }
            return PassResult::InternalError;
        }
        ctx.exec = std::move(exec);
        return PassResult::Ok;
    }

  private:
    erase::Options options_;
};

// C0003's help for what cgen::Output::hosted_only names: why, or what to write instead.
std::string hosted_only_help(const std::string& what) {
    if (what.starts_with("`fn main")) {
        return "export an entry point instead: `@export(\"kmain\") fn kmain()` (keel-build(1) "
               "TARGETS)";
    }
    if (what == "`std.io`") {
        return "it prints, and a freestanding program has nowhere to print to (keel-build(1) "
               "TARGETS)";
    }
    return "it allocates, and a freestanding program has no heap (keel-build(1) TARGETS, std(3))";
}

class CodegenPass final : public Pass {
  public:
    CodegenPass(std::string module, std::string source_path, bool paranoid,
                std::optional<std::string> tests, bool freestanding)
        : options_{.module = std::move(module),
                   .source_path = std::move(source_path),
                   .paranoid = paranoid,
                   .tests = std::move(tests),
                   .freestanding = freestanding} {}
    [[nodiscard]] std::string_view name() const override { return "codegen"; }
    [[nodiscard]] Stage stage() const override { return Stage::Codegen; }
    [[nodiscard]] bool needs_clean_input() const override { return true; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        if (!ctx.exec) {
            return missing(ctx, name(), "an erased module");
        }
        cgen::Output out = cgen::emit_c(*ctx.exec, ctx.names, ctx.sources, options_);
        if (!out.problems.empty()) {
            ctx.internal_errors.emplace_back("the C backend met what it cannot emit");
            for (std::string& p : out.problems) {
                ctx.internal_errors.push_back(std::move(p));
            }
            return PassResult::InternalError;
        }
        for (const auto& [what, at] : out.hosted_only) { // keel-build(1) TARGETS
            ctx.diags.report(
                Diagnostic(Code::C0003, at, what + " is not available in a freestanding program")
                    .with_help(hosted_only_help(what)));
        }
        ctx.c_source = std::move(out.c);
        ctx.has_main = out.has_main;
        return PassResult::Ok;
    }

  private:
    cgen::Options options_;
};

[[noreturn]] void internal_error(const char* file, int line, const char* expr, const char* msg) {
    std::fflush(stdout); // what was printed so far stays in order before the report
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): failure path; no allocation, no streams
    std::fprintf(stderr,
                 "keel: internal compiler error: %s:%d: %s: %s\n"
                 "This is a bug in keel, not in your program; please report it with the input.\n",
                 file, line, expr, msg);
    std::fflush(stderr);
    std::_Exit(static_cast<int>(ExitCode::InternalError));
}

} // namespace

std::unique_ptr<Pass> make_pass(Stage stage) {
    if (stage == Stage::Lex) {
        return std::make_unique<LexPass>();
    }
    if (stage == Stage::Parse) {
        return std::make_unique<ParsePass>();
    }
    if (stage == Stage::Resolve) {
        return std::make_unique<ResolvePass>();
    }
    if (stage == Stage::Types) {
        return std::make_unique<TypeCheckPass>();
    }
    if (stage == Stage::Own) {
        return std::make_unique<OwnPass>();
    }
    return std::make_unique<LowerPass>();
}

Pipeline front_end_pipeline() {
    Pipeline p;
    for (const Stage s :
         {Stage::Lex, Stage::Parse, Stage::Resolve, Stage::Types, Stage::Lower, Stage::Own}) {
        p.add(make_pass(s));
    }
    return p;
}

std::unique_ptr<Pass> make_own_pass(bool borrows) {
    return std::make_unique<OwnPass>(borrows);
}

std::unique_ptr<Pass> make_erase_pass(bool paranoid, bool tests) {
    return std::make_unique<ErasePass>(paranoid, tests);
}

std::unique_ptr<Pass> make_codegen_pass(std::string module, std::string source_path, bool paranoid,
                                        std::optional<std::string> tests, bool freestanding) {
    return std::make_unique<CodegenPass>(std::move(module), std::move(source_path), paranoid,
                                         std::move(tests), freestanding);
}

std::unique_ptr<Pass> make_prove_pass(SolverFactory solver, const proof::Options& options,
                                      bool own_only) {
    return std::make_unique<ProvePass>(std::move(solver), options, own_only);
}

void install_internal_error_handler() noexcept {
    (void)set_assertion_handler(&internal_error);
}

} // namespace keel::driver
