// Unit tests for the proof engine's scheduling (KEEL-035), with a fake solver whose verdict is in
// the goal's name and whose checks take random time: the report must not depend on -j or timing,
// fail_fast must give the sequential result, obligations run smallest first, and no solver is
// used by two threads.
#include "keel/proof.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using keel::logic::Sort;
using keel::logic::Term;

// Valid unless the goal is a variable named fail...; Unknown for unknown..., and for flaky... under
// an odd seed (KEEL-043).
class FakeSolver final : public keel::smt::ISolver {
  public:
    explicit FakeSolver(std::atomic<int>& made, std::vector<std::size_t>* log, std::mutex* m)
        : log_(log), mutex_(m) {
        made.fetch_add(1);
    }
    [[nodiscard]] std::string name() const override { return "fake"; }
    [[nodiscard]] std::string version() const override { return "1"; }
    [[nodiscard]] keel::smt::SolverResult check(const keel::logic::Query& q,
                                                const keel::smt::Limits& limits) override {
        if (busy_.exchange(true)) {
            shared_ = true; // two threads in one solver
        }
        thread_local std::mt19937 rng(std::random_device{}());
        std::this_thread::sleep_for(std::chrono::microseconds(rng() % 300));
        if (log_ != nullptr) {
            const std::lock_guard<std::mutex> lock(*mutex_);
            log_->push_back(keel::proof::size_of(q));
        }
        keel::smt::SolverResult r;
        const std::string& n = q.goal->name;
        r.verdict = n.starts_with("fail")                            ? keel::smt::Verdict::Invalid
                    : n.starts_with("unknown")                       ? keel::smt::Verdict::Unknown
                    : n.starts_with("flaky") && limits.seed % 2 == 1 ? keel::smt::Verdict::Unknown
                                                                     : keel::smt::Verdict::Valid;
        if (r.verdict == keel::smt::Verdict::Unknown) {
            r.reason = "timeout";
        }
        if (r.verdict == keel::smt::Verdict::Invalid) {
            r.model = keel::logic::Assignment{};
        }
        busy_ = false;
        return r;
    }
    static inline std::atomic<bool> shared_{false};

  private:
    std::atomic<bool> busy_{false};
    std::vector<std::size_t>* log_;
    std::mutex* mutex_;
};

// Obligations whose goals are Bool variables named by `goals`; obligation i carries i extra
// assumptions, so sizes grow with i unless `pad` says otherwise.
std::unique_ptr<keel::vc::Obligations> obligations(const std::vector<std::string>& goals,
                                                   const std::vector<int>& pad = {}) {
    auto out = std::make_unique<keel::vc::Obligations>();
    for (std::size_t i = 0; i < goals.size(); ++i) {
        keel::vc::Obligation o;
        o.kind = keel::vc::Kind::Assertion;
        o.query.goal = out->logic.var(goals[i], Sort::Bool);
        const int extra = pad.empty() ? static_cast<int>(i) : pad[i];
        for (int k = 0; k < extra; ++k) {
            o.query.assumptions.push_back(
                out->logic.var(goals[i] + "_a" + std::to_string(k), Sort::Bool));
        }
        o.span = keel::Span{};
        o.span.lo = static_cast<std::uint32_t>(i); // tells the diagnostics apart
        out->items.push_back(std::move(o));
    }
    return out;
}

struct Run {
    keel::proof::Report report;
    std::vector<std::uint32_t> where; // each diagnostic's span.lo, in order
};

Run run(const keel::vc::Obligations& obs, unsigned jobs, bool fail_fast,
        std::atomic<int>* made = nullptr) {
    std::atomic<int> local{0};
    std::atomic<int>& counter = made != nullptr ? *made : local;
    const keel::hir::Module module;
    Run r;
    r.report = keel::proof::prove(
        obs, [&] { return std::make_unique<FakeSolver>(counter, nullptr, nullptr); }, module,
        {.limits = {}, .fail_fast = fail_fast, .jobs = jobs, .cache = nullptr, .solver_id = {}});
    for (const auto& d : r.report.diagnostics) {
        r.where.push_back(d.primary ? d.primary->lo : UINT32_MAX);
    }
    return r;
}

} // namespace

TEST_CASE("prove: the same report for every -j, in obligation order") {
    std::vector<std::string> goals;
    for (int i = 0; i < 60; ++i) {
        goals.push_back(i % 7 == 3    ? "fail" + std::to_string(i)
                        : i % 11 == 5 ? "unknown" + std::to_string(i)
                                      : "ok" + std::to_string(i));
    }
    const auto obs = obligations(goals, std::vector<int>(60, 0));
    const Run one = run(*obs, 1, false);
    CHECK(one.report.failed == 13); // 9 fail, 4 more unknown (38 is both: it fails)
    CHECK(one.report.proven == 47);
    for (const unsigned jobs : {2U, 3U, 8U, 16U}) {
        for (int repeat = 0; repeat < 5; ++repeat) {
            const Run many = run(*obs, jobs, false);
            CHECK(many.where == one.where);
            CHECK(many.report.proven == one.report.proven);
            CHECK(many.report.failed == one.report.failed);
        }
    }
}

TEST_CASE("prove: fail_fast is the sequential result, whatever finishes first") {
    // obligation 2 is the first failure in order; 9 fails too, and is the smallest (runs first)
    std::vector<std::string> goals;
    for (int i = 0; i < 12; ++i) {
        goals.push_back((i == 2 || i == 9) ? "fail" + std::to_string(i) : "ok" + std::to_string(i));
    }
    std::vector<int> pad(12, 5);
    pad[9] = 0;
    const auto obs = obligations(goals, pad);
    for (const unsigned jobs : {1U, 2U, 8U}) {
        for (int repeat = 0; repeat < 10; ++repeat) {
            const Run r = run(*obs, jobs, true);
            CHECK(r.where == std::vector<std::uint32_t>{2});
            CHECK(r.report.proven == 2);
            CHECK(r.report.failed == 1);
            CHECK(r.report.skipped == 9);
        }
    }
}

TEST_CASE("prove: smallest first") {
    const auto obs = obligations({"a", "b", "c", "d"}, {6, 0, 3, 1});
    std::vector<std::size_t> log;
    std::mutex m;
    std::atomic<int> made{0};
    const keel::hir::Module module;
    (void)keel::proof::prove(
        *obs, [&] { return std::make_unique<FakeSolver>(made, &log, &m); }, module,
        {.limits = {}, .fail_fast = false, .jobs = 1, .cache = nullptr, .solver_id = {}});
    CHECK(log == std::vector<std::size_t>{1, 2, 4, 7}); // goal plus its padding
}

TEST_CASE("prove: one solver per worker, never shared, and none when nothing needs one") {
    FakeSolver::shared_ = false;
    std::vector<std::string> goals(200, "ok");
    for (std::size_t i = 0; i < goals.size(); ++i) {
        goals[i] += std::to_string(i);
    }
    const auto obs = obligations(goals, std::vector<int>(200, 0));
    std::atomic<int> made{0};
    (void)run(*obs, 4, false, &made);
    CHECK(made.load() <= 4);
    CHECK(made.load() >= 2); // several workers did run (200 tasks of up to 0.3 ms each)
    CHECK(!FakeSolver::shared_.load());

    auto unsupported = std::make_unique<keel::vc::Obligations>();
    keel::vc::Obligation o;
    o.kind = keel::vc::Kind::Unsupported;
    o.detail = "a construct";
    unsupported->items.push_back(o);
    std::atomic<int> none{0};
    const Run r = run(*unsupported, 4, false, &none);
    CHECK(none.load() == 0);
    CHECK(r.report.failed == 1);
}

TEST_CASE("prove: diagnostics in obligation order, not the order they ran (smallest first)") {
    // sizes fall with position, so they run last to first; failures at 1, 4 and 6
    std::vector<std::string> goals;
    std::vector<int> pad;
    for (int i = 0; i < 8; ++i) {
        goals.push_back((i == 1 || i == 4 || i == 6) ? "fail" + std::to_string(i)
                                                     : "ok" + std::to_string(i));
        pad.push_back(20 - 2 * i);
    }
    const auto obs = obligations(goals, pad);
    for (const unsigned jobs : {1U, 3U}) {
        CHECK(run(*obs, jobs, false).where == std::vector<std::uint32_t>{1, 4, 6});
    }
}

// ---- The proof cache (KEEL-038)

namespace {

Run run_cached(const keel::vc::Obligations& obs, keel::proof::IProofCache& cache,
               std::atomic<int>& made, unsigned jobs = 2, bool fail_fast = false) {
    const keel::hir::Module module;
    Run r;
    r.report = keel::proof::prove(
        obs, [&] { return std::make_unique<FakeSolver>(made, nullptr, nullptr); }, module,
        {.limits = {},
         .fail_fast = fail_fast,
         .jobs = jobs,
         .cache = &cache,
         .solver_id = "fake 1"});
    for (const auto& d : r.report.diagnostics) {
        r.where.push_back(d.primary ? d.primary->lo : UINT32_MAX);
    }
    return r;
}

} // namespace

TEST_CASE("cache: warm gives the cold report, proves nothing again, and keeps only proofs") {
    const auto obs = obligations({"ok0", "fail1", "ok2", "unknown3", "ok4"});
    keel::proof::MemoryCache cache;
    std::atomic<int> cold_made{0};
    const Run cold = run_cached(*obs, cache, cold_made);
    CHECK(cold.report.cached == 0);
    std::atomic<int> warm_made{0};
    const Run warm = run_cached(*obs, cache, warm_made);
    CHECK(warm.where == cold.where); // PROOF-001
    CHECK(warm.report.proven == cold.report.proven);
    CHECK(warm.report.failed == cold.report.failed);
    CHECK(warm.report.cached == 3);                        // the three proofs
    CHECK(warm.where == std::vector<std::uint32_t>{1, 3}); // failures are tried again
    CHECK(warm_made.load() >= 1);                          // ...which needs a solver
    // everything proven: a warm run needs no solver at all
    const auto good = obligations({"ok0", "ok1", "ok2"});
    std::atomic<int> m1{0};
    (void)run_cached(*good, cache, m1);
    std::atomic<int> m2{0};
    const Run all = run_cached(*good, cache, m2);
    CHECK(m2.load() == 0);
    CHECK(all.report.cached == 3);
}

TEST_CASE("cache: with fail_fast, cached counts only what is before the first failure") {
    const auto obs = obligations({"ok0", "ok1", "fail2", "ok3"});
    keel::proof::MemoryCache cache;
    std::atomic<int> made{0};
    (void)run_cached(*obs, cache, made, 1, false); // remember 0, 1 and 3
    const Run r = run_cached(*obs, cache, made, 2, true);
    CHECK(r.where == std::vector<std::uint32_t>{2});
    CHECK(r.report.proven == 2);
    CHECK(r.report.cached == 2);
    CHECK(r.report.skipped == 1);
}

TEST_CASE("cache_key: renaming does not change it, the query and the solver do") {
    keel::logic::Logic l;
    const auto q = [&](const char* x, const char* y, int k) {
        keel::logic::Query out;
        const Term vx = l.var(x, Sort::Int);
        const Term vy = l.var(y, Sort::Int);
        out.assumptions = {l.lt(vx, vy)};
        out.goal = l.le(vx, l.add({vy, l.lit(k)}));
        return out;
    };
    const std::string base = keel::proof::cache_key(q("a", "b", 0), "z3 4.13.4");
    CHECK(base.size() == 64);
    CHECK(keel::proof::cache_key(q("p@2", "q@7", 0), "z3 4.13.4") == base); // renamed
    CHECK(keel::proof::cache_key(q("a", "b", 1), "z3 4.13.4") != base);     // another query
    CHECK(keel::proof::cache_key(q("a", "b", 0), "z3 4.14.0") != base);     // another solver
}

TEST_CASE(
    "DiskCache: a proof survives the process, in <dir>/<key[0..2]>/, a bad directory is none") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("keel-cache-test-" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    const std::string key(64, 'a');
    {
        keel::proof::DiskCache cache(dir.string());
        CHECK(!cache.has(key));
        cache.put(key);
        CHECK(cache.has(key));
    }
    keel::proof::DiskCache again(dir.string()); // a later run
    CHECK(again.has(key));
    CHECK(!again.has(std::string(64, 'b')));
    CHECK(std::filesystem::is_regular_file(dir / "aa" / key));
    again.put(key); // twice: the same entry
    CHECK(again.has(key));
    // a cache directory that is a file: nothing is remembered, and nothing fails
    const std::filesystem::path file = dir / "not-a-dir";
    { std::ofstream(file) << "x"; }
    keel::proof::DiskCache broken((file / "proofs").string());
    broken.put(key);
    CHECK(!broken.has(key));
    std::filesystem::remove_all(dir, ec);
}

namespace {

// Raises `cancel` as it checks its first obligation: an edit arriving mid-run (keel-lsp(1)).
class CancellingSolver final : public keel::smt::ISolver {
  public:
    explicit CancellingSolver(std::atomic<bool>& cancel, std::atomic<int>& checks)
        : cancel_(&cancel), checks_(&checks) {}
    [[nodiscard]] std::string name() const override { return "cancelling"; }
    [[nodiscard]] std::string version() const override { return "1"; }
    [[nodiscard]] keel::smt::SolverResult check(const keel::logic::Query&,
                                                const keel::smt::Limits&) override {
        checks_->fetch_add(1);
        cancel_->store(true);
        keel::smt::SolverResult r;
        r.verdict = keel::smt::Verdict::Valid;
        return r;
    }

  private:
    std::atomic<bool>* cancel_;
    std::atomic<int>* checks_;
};

} // namespace

TEST_CASE("prove: cancel stops it before the next obligation, the rest skipped and untried") {
    const auto obs = obligations({"a", "b", "c", "d", "e"});
    const keel::hir::Module module;
    std::atomic<bool> cancel{false};
    std::atomic<int> checks{0};
    keel::proof::Options options{
        .limits = {}, .fail_fast = false, .jobs = 1, .cache = nullptr, .solver_id = {}};
    options.cancel = &cancel;
    const keel::proof::Report r = keel::proof::prove(
        *obs, [&] { return std::make_unique<CancellingSolver>(cancel, checks); }, module, options);
    CHECK(checks.load() == 1);
    CHECK(r.cancelled);
    CHECK(r.proven == 1);
    CHECK(r.skipped == 4);
    CHECK(r.diagnostics.empty()); // nothing failed: the skipped were never tried
    std::size_t skipped = 0;
    for (const keel::proof::Outcome& o : r.outcomes) {
        skipped += o.status == keel::proof::Status::Skipped ? 1 : 0;
    }
    CHECK(skipped == 4);
}

TEST_CASE("prove: cancelled before it starts it tries nothing, and never cancelled it is whole") {
    const auto obs = obligations({"a", "b", "c"});
    const keel::hir::Module module;
    std::atomic<bool> cancel{true};
    std::atomic<int> checks{0};
    keel::proof::Options options{
        .limits = {}, .fail_fast = false, .jobs = 2, .cache = nullptr, .solver_id = {}};
    options.cancel = &cancel;
    const auto make = [&] { return std::make_unique<CancellingSolver>(cancel, checks); };
    const keel::proof::Report none = keel::proof::prove(*obs, make, module, options);
    CHECK(checks.load() == 0);
    CHECK(none.cancelled);
    CHECK(none.skipped == 3);
    const Run whole = run(*obs, 2, false); // no cancel flag
    CHECK(!whole.report.cancelled);
    CHECK(whole.report.proven == 3);
}

// ---- --stability and --cross (keel-prove(1), KEEL-043)

namespace {

// A cache that counts what it is asked.
class CountingCache final : public keel::proof::IProofCache {
  public:
    [[nodiscard]] bool has(const std::string& key) override {
        ++reads;
        return inner.has(key);
    }
    void put(const std::string& key) override {
        ++writes;
        inner.put(key);
    }
    keel::proof::MemoryCache inner;
    int reads = 0;
    int writes = 0;
};

keel::proof::Report run_with(const keel::vc::Obligations& obs, keel::proof::Options options,
                             std::atomic<int>& made) {
    const keel::hir::Module module;
    return keel::proof::prove(
        obs, [&] { return std::make_unique<FakeSolver>(made, nullptr, nullptr); }, module, options);
}

} // namespace

TEST_CASE("stability: W0100 after the obligation's own diagnostic, and the cache untouched") {
    const auto obs = obligations({"ok0", "flaky1", "fail2", "flaky3"});
    CountingCache cache;
    std::atomic<int> made{0};
    for (const unsigned jobs : {1U, 3U}) {
        keel::proof::Options options;
        options.jobs = jobs;
        options.cache = &cache;
        options.solver_id = "fake 1";
        options.stability = 3;
        const auto r = run_with(*obs, options, made);
        CHECK(r.flaky == 2);
        CHECK(r.proven == 3);
        CHECK(r.failed == 1);
        REQUIRE(r.diagnostics.size() == 3);
        CHECK(r.diagnostics[0].code == keel::Code::W0100);
        CHECK(r.diagnostics[0].primary->lo == 1);
        CHECK(r.diagnostics[1].primary->lo == 2); // fail2's own: a refutation every time
        CHECK(r.diagnostics[2].code == keel::Code::W0100);
        CHECK(r.diagnostics[2].notes ==
              std::vector<std::string>{"proven under seeds 0, 2; not proven under 1 (timeout), "
                                       "3 (timeout)"});
    }
    CHECK(cache.reads == 0);
    CHECK(cache.writes == 0);
}

TEST_CASE("cross: every obligation to both, proofs written but not read, agreement counted") {
    const auto obs = obligations({"ok0", "fail1", "unknown2", "ok3"});
    CountingCache cache;
    cache.inner.put(keel::proof::cache_key(obs->items[0].query, "fake 1")); // would answer ok0
    std::atomic<int> made{0};
    std::atomic<int> second_made{0};
    keel::proof::Options options;
    options.jobs = 2;
    options.cache = &cache;
    options.solver_id = "fake 1";
    options.cross = [&] { return std::make_unique<FakeSolver>(second_made, nullptr, nullptr); };
    const auto r = run_with(*obs, options, made);
    REQUIRE(r.cross.has_value());
    CHECK(r.cached == 0);
    CHECK(cache.reads == 0);
    CHECK(cache.writes == 2);
    CHECK(r.cross->first == "fake");
    CHECK(r.cross->second == "fake");
    CHECK(r.cross->second_version == "1");
    CHECK(r.cross->checked == 4);
    CHECK(r.cross->agree == 3);
    CHECK(r.cross->undecided_first == 1);
    CHECK(r.cross->undecided_second == 1);
    CHECK(r.cross->disagreements.empty());
    CHECK(second_made.load() >= 1);
    CHECK(second_made.load() <= 2); // one per worker

    // the second refutes everything: the two proofs are disagreements
    auto with_vars = obligations({"ok0", "fail1", "unknown2", "ok3"});
    for (const auto& [name, logic] : {std::pair{"a", "a@1"}, std::pair{"b", "b"}}) {
        keel::vc::SourceVar v;
        v.name = name;
        v.logic = logic;
        with_vars->items[3].vars.push_back(v);
    }
    options.cross = [] {
        struct Refutes final : keel::smt::ISolver { // a = 7, and no value for b
            [[nodiscard]] std::string name() const override { return "no"; }
            [[nodiscard]] std::string version() const override { return "0"; }
            [[nodiscard]] keel::smt::SolverResult check(const keel::logic::Query&,
                                                        const keel::smt::Limits&) override {
                keel::smt::SolverResult r;
                r.verdict = keel::smt::Verdict::Invalid;
                r.model = keel::logic::Assignment{
                    {"a@1", keel::logic::Value{.sort = Sort::Int, .number = 7}}};
                return r;
            }
        };
        return std::make_unique<Refutes>();
    };
    const auto shown = run_with(*with_vars, options, made);
    REQUIRE(shown.cross->disagreements.size() == 2);
    CHECK(shown.cross->disagreements[1].second == "refuted, with a = 7"); // its counterexample

    options.cross = [] {
        struct No final : keel::smt::ISolver {
            [[nodiscard]] std::string name() const override { return "no"; }
            [[nodiscard]] std::string version() const override { return "0"; }
            [[nodiscard]] keel::smt::SolverResult check(const keel::logic::Query&,
                                                        const keel::smt::Limits&) override {
                keel::smt::SolverResult r;
                r.verdict = keel::smt::Verdict::Invalid;
                r.model = keel::logic::Assignment{};
                return r;
            }
        };
        return std::make_unique<No>();
    };
    const auto d = run_with(*obs, options, made);
    REQUIRE(d.cross->disagreements.size() == 2);
    CHECK(d.cross->disagreements[0].obligation == 0);
    CHECK(d.cross->disagreements[0].first == "proven");
    CHECK(d.cross->disagreements[0].second == "refuted");
    CHECK(d.cross->disagreements[1].obligation == 3);
    CHECK(d.cross->agree == 1); // fail1
}
