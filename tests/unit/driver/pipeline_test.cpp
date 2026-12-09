// Unit tests for the pass pipeline (KEEL-051), with fake passes: order, --stop-after, the error
// barrier, internal errors, timings, the toolchain seam, and the internal-error handler.
#include "keel/driver.h"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

using keel::driver::CompilerContext;
using keel::driver::PassResult;
using keel::driver::Pipeline;
using keel::driver::PipelineResult;
using keel::driver::Stage;

// Records that it ran; may report an error or an internal error.
class FakePass final : public keel::driver::Pass {
  public:
    FakePass(std::string name, Stage stage, std::vector<std::string>* log, bool clean = false,
             bool reports_error = false, bool breaks = false)
        : name_(std::move(name)), stage_(stage), log_(log), clean_(clean),
          reports_error_(reports_error), breaks_(breaks) {}
    [[nodiscard]] std::string_view name() const override { return name_; }
    [[nodiscard]] Stage stage() const override { return stage_; }
    [[nodiscard]] bool needs_clean_input() const override { return clean_; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        log_->push_back(name_);
        if (reports_error_) {
            ctx.diags.report(keel::Diagnostic(keel::Code::T0001, std::nullopt, "fake"));
        }
        if (breaks_) {
            ctx.internal_errors.emplace_back("fake failure in " + name_);
            return PassResult::InternalError;
        }
        return PassResult::Ok;
    }

  private:
    std::string name_;
    Stage stage_;
    std::vector<std::string>* log_;
    bool clean_;
    bool reports_error_;
    bool breaks_;
};

struct Fixture {
    std::vector<std::string> log;
    Pipeline p;
    void add(const std::string& name, Stage s, bool clean = false, bool error = false,
             bool breaks = false) {
        p.add(std::make_unique<FakePass>(name, s, &log, clean, error, breaks));
    }
};

} // namespace

TEST_CASE("passes run in order, up to and including the stop stage") {
    Fixture f;
    f.add("a", Stage::Lex);
    f.add("b", Stage::Parse);
    f.add("c", Stage::Types);
    f.add("d", Stage::Lower, true);
    CompilerContext ctx;
    CHECK(f.p.run(ctx, Stage::Lower) == PipelineResult::Completed);
    CHECK(f.log == std::vector<std::string>{"a", "b", "c", "d"});
    f.log.clear();
    CompilerContext ctx2;
    CHECK(f.p.run(ctx2, Stage::Parse) == PipelineResult::Completed);
    CHECK(f.log == std::vector<std::string>{"a", "b"});
    CHECK(ctx2.timings.size() == 2);
    CHECK(ctx2.timings[1].pass == "b");
}

TEST_CASE("the error barrier: front-end passes run after errors, clean-input passes do not") {
    Fixture f;
    f.add("lex", Stage::Lex, false, true); // reports an error
    f.add("parse", Stage::Parse);          // recovers: still runs
    f.add("lower", Stage::Lower, true);    // needs a clean program: stopped
    f.add("after", Stage::Lower);          // never reached
    CompilerContext ctx;
    CHECK(f.p.run(ctx, Stage::Lower) == PipelineResult::Barrier);
    CHECK(f.log == std::vector<std::string>{"lex", "parse"});
    CHECK(ctx.timings.size() == 2); // only passes that ran are timed
}

TEST_CASE("an internal error stops the pipeline and is reported") {
    Fixture f;
    f.add("a", Stage::Lex);
    f.add("b", Stage::Parse, false, false, true);
    f.add("c", Stage::Types);
    CompilerContext ctx;
    CHECK(f.p.run(ctx, Stage::Lower) == PipelineResult::InternalError);
    CHECK(f.log == std::vector<std::string>{"a", "b"});
    CHECK(ctx.internal_errors == std::vector<std::string>{"fake failure in b"});
}

TEST_CASE("a pass without its input reports an internal error instead of crashing") {
    CompilerContext ctx;
    Pipeline p;
    p.add(keel::driver::make_pass(Stage::Types)); // no lex, parse or resolve before it
    CHECK(p.run(ctx, Stage::Lower) == PipelineResult::InternalError);
    CHECK(ctx.internal_errors ==
          std::vector<std::string>{"the types pass ran without a resolved module"});
}

TEST_CASE("the front-end pipeline has the six passes of keel check, in stage order") {
    const Pipeline p = keel::driver::front_end_pipeline();
    CHECK(p.size() == 6); // lex, parse, resolve, types, lower, own (KEEL-071)
}

// Runs the real passes up to types, then breaks what the checker recorded, as a checker bug would.
class Sabotage final : public keel::driver::Pass {
  public:
    [[nodiscard]] std::string_view name() const override { return "sabotage"; }
    [[nodiscard]] Stage stage() const override { return Stage::Types; }
    [[nodiscard]] PassResult run(CompilerContext& ctx) override {
        for (auto& [expr, type] : ctx.typing->exprs) {
            type = ctx.typing->types.boolean(); // every expression "is" a bool
        }
        return PassResult::Ok;
    }
};

TEST_CASE("the lower pass turns a validator objection into an internal error") {
    CompilerContext ctx;
    ctx.file = ctx.sources.add("f.kl", "fn f(a: u8) -> u8 = a + 1\n");
    Pipeline p;
    for (const Stage s : {Stage::Lex, Stage::Parse, Stage::Resolve, Stage::Types}) {
        p.add(keel::driver::make_pass(s));
    }
    p.add(std::make_unique<Sabotage>());
    p.add(keel::driver::make_pass(Stage::Lower));
    CHECK(p.run(ctx, Stage::Lower) == PipelineResult::InternalError);
    REQUIRE(!ctx.internal_errors.empty());
    CHECK(ctx.internal_errors[0] == "the HIR validator rejected the lowered program");
    CHECK(ctx.internal_errors.size() > 1); // and what it objected to
    CHECK(!ctx.hir);

    CompilerContext good; // the same program, unsabotaged, lowers
    good.file = good.sources.add("f.kl", "fn f(a: u8) -> u8 = a + 1\n");
    CHECK(keel::driver::front_end_pipeline().run(good, Stage::Lower) == PipelineResult::Completed);
    CHECK(good.hir.has_value());
}

TEST_CASE("keel check through a toolchain: an internal error exits 3, without diagnostics") {
    std::vector<std::string> log;
    const keel::driver::Toolchain tools{.check_pipeline = [&log] {
        Pipeline p;
        p.add(std::make_unique<FakePass>("fake", Stage::Lex, &log, false, true, true));
        return p;
    }};
    std::ostringstream out;
    std::ostringstream err;
    const std::string add = std::string(KEEL_SOURCE_DIR) + "/examples/add.kl";
    const std::vector<std::string_view> args{"check", add};
    const int code = keel::driver::run(args, {.out = &out, .err = &err}, tools);
    CHECK(code == 3);
    CHECK(log == std::vector<std::string>{"fake"});
    CHECK(out.str().empty()); // the error the fake reported is not printed: state is untrusted
    CHECK(err.str() == "keel: internal compiler error: fake failure in fake\n"
                       "This is a bug in keel, not in your program; please report it with the "
                       "input.\n");
}

TEST_CASE("--time-passes prints one line per pass that ran, on stderr") {
    std::ostringstream out;
    std::ostringstream err;
    const std::string add = std::string(KEEL_SOURCE_DIR) + "/examples/add.kl";
    const std::vector<std::string_view> args{"--time-passes", "check", "--stop-after=parse", add};
    CHECK(keel::driver::run(args, {.out = &out, .err = &err}) == 0);
    CHECK(out.str().empty());
    const std::string e = err.str();
    CHECK(e.starts_with("time: lex "));
    CHECK(e.find("\ntime: parse ") != std::string::npos);
    CHECK(e.find("resolve") == std::string::npos);
}

TEST_CASE("a failed assertion is an internal compiler error: stderr says so, exit 3") {
    std::array<int, 2> pipe_fds{};
    REQUIRE(pipe(pipe_fds.data()) == 0);
    const pid_t child = fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        dup2(pipe_fds[1], STDERR_FILENO);
        keel::driver::install_internal_error_handler();
        keel::detail::assertion_failed("x.cpp", 7, "a == b", "what broke"); // never returns
    }
    close(pipe_fds[1]);
    std::string err;
    std::array<char, 256> buf{};
    for (ssize_t n = 0; (n = read(pipe_fds[0], buf.data(), buf.size())) > 0;) {
        err.append(buf.data(), static_cast<std::size_t>(n));
    }
    close(pipe_fds[0]);
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 3);
    CHECK(err == "keel: internal compiler error: x.cpp:7: a == b: what broke\n"
                 "This is a bug in keel, not in your program; please report it with the input.\n");
}

TEST_CASE("the ownership pass makes an aliasing-validator objection an internal error") {
    // With the borrow checker off, a program it would reject reaches the validator (KEEL-075).
    const char* src = "fn f() -> u32 {\n    var n: u32 = 1\n    let r = &mut n\n"
                      "    let k = n\n    *r = 2\n    k\n}\n";
    const auto front = [&](CompilerContext& ctx, bool borrows) {
        ctx.file = ctx.sources.add("f.kl", src);
        Pipeline p;
        for (const Stage s :
             {Stage::Lex, Stage::Parse, Stage::Resolve, Stage::Types, Stage::Lower}) {
            p.add(keel::driver::make_pass(s));
        }
        p.add(keel::driver::make_own_pass(borrows));
        return p.run(ctx, Stage::Own);
    };
    CompilerContext checked; // the checker reports it: no validator, no internal error
    CHECK(front(checked, true) == PipelineResult::Completed);
    CHECK(checked.diags.error_count() == 1);
    CHECK(checked.internal_errors.empty());

    CompilerContext unchecked;
    const PipelineResult r = front(unchecked, false);
    if (KEEL_ASSERTIONS) {
        CHECK(r == PipelineResult::InternalError);
        REQUIRE(unchecked.internal_errors.size() == 2);
        CHECK(unchecked.internal_errors[0] ==
              "the aliasing validator disagrees with the borrow checker");
        CHECK(unchecked.internal_errors[1] ==
              "f.kl:4:13: a read under a live `&mut` loan (loan at f.kl:3:13) in fn f");
    } else {
        CHECK(r == PipelineResult::Completed); // release builds do not run it
    }
}
