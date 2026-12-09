// keel/proof.h: the public interface of keel_proof, and the only header other libraries may
// include. Responsibility: Proof engine: scheduling, cache, counterexamples, stability. Design:
// docs/architecture/08-proof-engine.md · Implemented by: KEEL-032, KEEL-034, KEEL-035 (cache:
// KEEL-038)
#pragma once

#include "keel/diag.h"
#include "keel/hir.h"
#include "keel/smt.h"
#include "keel/vc.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace keel::proof {

// Makes one solver; each worker makes its own (a solver is not shared between threads).
using SolverFactory = std::function<std::unique_ptr<smt::ISolver>()>;

// ---- The proof cache (docs/architecture/08-proof-engine.md section 3, KEEL-038)

// Proven obligations, by key (cache_key). Only proofs are stored: a failure is always re-tried.
// Every method may be called from several workers at once.
class IProofCache {
  public:
    IProofCache() = default;
    IProofCache(const IProofCache&) = delete;
    IProofCache& operator=(const IProofCache&) = delete;
    IProofCache(IProofCache&&) = delete;
    IProofCache& operator=(IProofCache&&) = delete;
    virtual ~IProofCache() = default;

    [[nodiscard]] virtual bool has(const std::string& key) = 0; // proven before
    virtual void put(const std::string& key) = 0;               // proven now
};

// In memory, for one process (tests, and a future watch mode).
class MemoryCache final : public IProofCache {
  public:
    [[nodiscard]] bool has(const std::string& key) override;
    void put(const std::string& key) override;

  private:
    std::mutex mutex_;
    std::set<std::string> keys_;
};

// On disk, in `dir` (.keel/cache/proofs): one empty file per proof, at <dir>/<key[0..2]>/<key>.
// Empty, so creating it is writing it whole: concurrent writers (several `keel prove`s, or
// workers) never leave a partial entry. A directory that cannot be written is no cache at all:
// the proof goes on.
class DiskCache final : public IProofCache {
  public:
    explicit DiskCache(std::string dir) : dir_(std::move(dir)) {}
    [[nodiscard]] bool has(const std::string& key) override;
    void put(const std::string& key) override;

  private:
    std::string dir_;
};

// The cache key of a query proven by the solver `solver_id` ("z3 4.13.4"): the SHA-256 of a format
// tag, the solver id and the normalized query's SMT-LIB. Normalized, so renamed variables (another
// function's numbering) do not change it; the solver id, so a new solver version starts afresh.
// The timeout is not in it: a proof is a proof at any timeout.
[[nodiscard]] std::string cache_key(const logic::Query& query, std::string_view solver_id);

struct Options {
    smt::Limits limits;
    bool fail_fast = false;       // stop at the first obligation (in order) that is not proven
    unsigned jobs = 0;            // workers; 0: one per hardware thread
    IProofCache* cache = nullptr; // none: prove everything (`--no-cache`)
    std::string solver_id;        // part of every cache key; required with a cache
    // keel-lsp(1): once this is true, no further obligation is started; those not started are
    // skipped, and the report says it was cancelled. Null: never.
    const std::atomic<bool>* cancel = nullptr;
    // keel-prove(1) STABILITY (KEEL-043): also prove every obligation under seeds 1 to
    // `stability`; one whose verdict differs is W0100. Not 0: the cache is neither read nor
    // written.
    unsigned stability = 0;
    // keel-prove(1) CROSS-CHECKING (KEEL-043): a second solver that proves every obligation too.
    // Set: the cache is not read (proofs are still written), and the report says how they agreed.
    SolverFactory cross = {}; // NOLINT(readability-redundant-member-init): see Toolchain::lsp
};

// What happened to one obligation (KEEL-039: --explain, --timings).
enum class Status : std::uint8_t {
    Proven,
    Cached,      // proven, by the cache
    Failed,      // a counterexample exists
    Unknown,     // the solver gave up: V0011
    Unsupported, // a construct the prover cannot handle yet: V0011
    Skipped,     // not tried: after the first failure, with fail_fast
};
[[nodiscard]] std::string_view status_name(Status s) noexcept; // "proven", "proven (cached)", ...

struct Outcome {
    Status status = Status::Skipped;
    std::chrono::nanoseconds time{}; // solving it; zero when it was not solved
};

// keel-prove(1) CROSS-CHECKING: one solver proved what the other refuted.
struct Disagreement {
    std::size_t obligation = 0; // its index in the obligations
    std::string first;          // "proven", or "refuted, with a = 4294967295, b = 1"
    std::string second;
};

// How keel's solver and the second agreed (Options::cross).
struct CrossCheck {
    std::string first;          // keel's solver's name: "z3" (empty when none was made)
    std::string second;         // the other's: "cvc5"
    std::string second_version; // "1.3.1"
    std::size_t checked = 0;
    std::size_t agree = 0;            // both decided, the same way
    std::size_t undecided_second = 0; // the second gave up
    std::size_t undecided_first = 0;  // keel's gave up
    std::vector<Disagreement> disagreements;
};

struct Report {
    std::vector<Outcome> outcomes;       // one per obligation, in obligation order
    std::vector<Diagnostic> diagnostics; // one per obligation not proven
    std::size_t proven = 0;
    std::size_t failed = 0;  // counterexample, unknown, or not supported yet
    std::size_t skipped = 0; // not tried, after a failure with fail_fast
    std::size_t cached = 0;  // of `proven`, those the cache already knew
    bool cancelled = false;  // Options::cancel stopped it: the skipped ones were never tried
    std::size_t flaky = 0;   // W0100s among the diagnostics (Options::stability)
    std::optional<CrossCheck> cross; // with Options::cross
};

// Discharges every obligation (docs/architecture/08-proof-engine.md section 2) and reports each one
// that is not proven as its V code, with a counterexample when there is one. `module` gives the
// source types the counterexample's values are written in.
//
// Scheduling (section 4): `options.jobs` workers, each with a solver from `make`, take the
// obligations smallest first. The report does not depend on the number of workers or on timing:
// diagnostics are in obligation order, and with fail_fast the result is the sequential one (the
// first failing obligation in order reported, those before it proven, those after it skipped).
[[nodiscard]] Report prove(const vc::Obligations& obligations, const SolverFactory& make,
                           const hir::Module& module, const Options& options);

// The keel-errors(7) code of an obligation of kind `k` (V0001 ...).
[[nodiscard]] Code code_for(vc::Kind k) noexcept;

// The size of a query: the distinct terms of its assumptions and goal (the scheduling order).
[[nodiscard]] std::size_t size_of(const logic::Query& query);

// A value written as a Keel literal of type `type`: `4294967295`, `-1`, `true` (KEEL-034).
[[nodiscard]] std::string render(const logic::Value& value, const hir::Module& module,
                                 hir::TypeId type);

} // namespace keel::proof
