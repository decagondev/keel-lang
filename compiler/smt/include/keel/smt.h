// keel/smt.h: the public interface of keel_smt, and the only header other libraries may include.
// Responsibility: ISolver interface and solver backends (Z3, and cvc5 when built with it).
// Knows nothing about Keel.
// Design: docs/architecture/08-proof-engine.md · Implemented by: KEEL-031
#pragma once

#include "keel/logic.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace keel::smt {

// The version of the Z3 library this process is running with, as "4.13.4": what `keel --version`
// prints (keel(1)). Asked of the loaded library, so a different libz3 at run time shows up.
[[nodiscard]] std::string z3_version();

enum class Verdict : std::uint8_t {
    Valid,   // the goal follows from the assumptions for every value: proven
    Invalid, // a counterexample exists, in `model`
    Unknown, // the solver could not decide: `reason` says why (a timeout counts as unknown)
};

struct Limits {
    std::chrono::milliseconds timeout{2000}; // keel.toml [proof] timeout_ms (section 4)
    std::uint64_t resource_limit = 0;        // 0: none. Deterministic, unlike a timeout
    unsigned seed = 0;                       // the solver's random seed (`--stability`, W6)
};

struct SolverResult {
    Verdict verdict = Verdict::Unknown;
    // Invalid: a value for every free variable of the query that makes the assumptions true and
    // the goal false. Values that do not fit in 128 bits are left out.
    std::optional<logic::Assignment> model;
    std::string reason; // Unknown: why ("timeout", "incomplete quantifiers", "ill-formed: ...")
    std::chrono::nanoseconds time{};
};

// A decision procedure for logic queries. Every implementation passes the conformance suite
// (tests/harness/smt_conformance.h) and SMT-001: it is substitutable (Liskov).
class ISolver {
  public:
    ISolver() = default;
    ISolver(const ISolver&) = delete;
    ISolver& operator=(const ISolver&) = delete;
    ISolver(ISolver&&) = delete;
    ISolver& operator=(ISolver&&) = delete;
    virtual ~ISolver() = default;

    [[nodiscard]] virtual std::string name() const = 0;    // "z3"
    [[nodiscard]] virtual std::string version() const = 0; // "4.13.4"
    // Is the query valid? An ill-formed query (logic::well_formed) is Unknown, never a crash.
    [[nodiscard]] virtual SolverResult check(const logic::Query& query, const Limits& limits) = 0;
};

// Z3 through its C API. Each check uses a fresh Z3 context, so no state carries from one query
// to the next. Not thread-safe: one per thread (section 1).
[[nodiscard]] std::unique_ptr<ISolver> make_z3_solver();

// cvc5 (keel-prove(1) CROSS-CHECKING, KEEL-043), optional: its version, "1.3.1", or "" when keel is
// built without it.
[[nodiscard]] std::string cvc5_version();

// cvc5 through its C API, or null when keel is built without it. Each check uses a fresh term
// manager and solver, as Z3's does a fresh context. Not thread-safe: one per thread.
[[nodiscard]] std::unique_ptr<ISolver> make_cvc5_solver();

} // namespace keel::smt
