---
title: Proof Engine and Solvers
section: architecture
summary: The ISolver abstraction, Z3 backend, scheduling, caching, counterexamples and proof stability.
---

# Proof Engine and Solvers

The proof engine takes obligations, decides which need solving, runs them in parallel against a solver, and turns answers into diagnostics.

## 1. Components

```mermaid
classDiagram
    class ISolver {
        <<interface>>
        +check(Obligation, Limits) SolverResult
        +name() string
        +version() string
    }
    class Z3Solver
    class Cvc5Solver
    class SmtLibFileSolver {
        writes .smt2 and calls an external binary
    }
    class SolverResult {
        +Verdict verdict: Valid, Invalid, Unknown
        +optional~Model~ model
        +string reason
        +duration time
    }
    class ProofEngine {
        +prove(vector~Obligation~) ProofReport
        -ISolverFactory& factory
        -IProofCache& cache
        -ThreadPool pool
    }
    class IProofCache {
        <<interface>>
        +get(Hash) optional~CachedVerdict~
        +put(Hash, CachedVerdict)
    }
    class DiskCache
    class MemoryCache
    class CexMapper {
        +map(Model, vector~SourceVar~) Counterexample
    }
    ISolver <|.. Z3Solver
    ISolver <|.. Cvc5Solver
    ISolver <|.. SmtLibFileSolver
    IProofCache <|.. DiskCache
    IProofCache <|.. MemoryCache
    ProofEngine --> ISolver
    ProofEngine --> IProofCache
    ProofEngine --> CexMapper
```

- `ISolver` speaks `logic::Formula`, never Keel HIR (dependency inversion).
- **One solver context per worker thread.** Z3 contexts are not thread-safe, so each worker owns one.
- `SmtLibFileSolver` exists for debugging and for checking against other solvers. `keel prove --smt-out dir/` writes every query as a standalone `.smt2` file that anyone can replay.

## 2. Flow for one obligation

```mermaid
flowchart TD
    O["Obligation"] --> N["normalize: canonical names, sorted declarations"]
    N --> H["hash = sha256(normalized SMT-LIB + solver id + version + options)"]
    H --> Q{"cache hit?"}
    Q -->|"yes: Valid"| OK["proven (cached)"]
    Q -->|"no"| S["solver.check(not goal) with timeout"]
    S --> R{"result"}
    R -->|"unsat"| V["Valid: store in cache"]
    R -->|"sat"| X["Invalid: map model to counterexample"]
    R -->|"unknown / timeout"| U["V0011: Unknown (failure)"]
    V --> OK
    X --> D["diagnostic with counterexample"]
    U --> D
```

Validity is checked the standard way: assert `¬goal` under the context. `unsat` means the goal is valid. `sat` means there is a counterexample.

**Only `Valid` results are cached.** Failures are always re-run, so a user never sees a stale error.

## 3. Cache

- Location: `.keel/cache/proofs/` inside the project. It is content-addressed, one small file per hash, safe to delete and safe to share in CI.
- The key includes the solver version and options, so upgrading Z3 invalidates the cache automatically.
- Because verification is modular, editing a function body invalidates only that function's obligations. Editing a contract invalidates its callers too.

## 4. Scheduling

- Obligations are independent and run on a thread pool (`-j N`, default: number of cores).
- **Smallest first**: obligations are sorted by formula size. Cheap ones finish quickly, so the user sees most results within milliseconds.
- **Timeouts**: default 2 s per obligation, set in `keel.toml` as `[proof] timeout_ms`, overridable per function with `@timeout(5000)`. A timeout is `V0011` and **counts as a failure** (P1).
- `--fail-fast` stops at the first failure, which suits agent loops.

## 5. Counterexamples

```mermaid
sequenceDiagram
    participant Z as Z3
    participant M as CexMapper
    participant D as Diagnostic
    Z-->>M: model {r_head_0: 4294967295, r_len_0: 1, ...}
    M->>M: map SSA names back to source variables at the failing span
    M->>M: render values in source types (u32, structs, arrays as [a, b, ...])
    M-->>D: counterexample: r.head = 4294967295, r.len = 1
```

Each `Obligation` carries its `SourceVar` list (the SSA name, source name and type), so the mapping is exact. Arrays are shown as sparse lists of the relevant indices only.

## 6. Proof stability

| Mechanism | Purpose |
|---|---|
| `keel prove --stability N` | Re-run every obligation under seeds 1 to N (the first run is seed 0), without the cache. Any variance is reported as `W0100 flaky proof`, whose note lists the seeds (KEEL-043). |
| Nightly CI | Lane `cross`: `--stability 5 --cross cvc5` over std, the examples and the proof corpus (`tools/ci/cross_check.py`). Any W0100 or disagreement fails it. |
| `--timings` | Per-obligation times. The slowest 10 are listed so they can be fixed early. |
| Opaque spec functions | Small contexts (see [Verification](07-verification.md) §7). |
| Pinned solver version | Z3 version pinned in CMake. Upgrades are deliberate pull requests with a stability run. |

## 7. Cross-checking (TCB mitigation)

`keel prove --cross cvc5` runs every obligation on a second solver. Disagreements (one says `Valid`, the other says `Invalid`) are treated as release-blocking bugs and recorded in `living/BUGS_AND_MITIGATIONS.md`. Nightly CI runs this on the std library and examples.

How it is built (KEEL-043):

- **The backend.** `Cvc5Solver` (compiler/smt/src/cvc5.cpp) translates the logic IR through cvc5's C API, in process, with a fresh term manager and solver per check, as Z3's backend uses a fresh context. Timeout, resource limit and seed are cvc5's `tlimit-per`, `rlimit-per` and `seed`. **One check at a time:** a process-wide mutex serializes cvc5's checks, because cvc5 1.3.1 corrupts the heap with solver instances on several threads at once (BUG-0061, upstream cvc5/cvc5#10256). Z3's checks still run in parallel.
- **Misuse exits.** cvc5's C API has no error returns: a misuse prints a message and exits. So the translation builds only well-formed terms. The query has already passed `logic::well_formed`; an n-ary operator with fewer operands than cvc5 takes is built as what it means (`and()` is `true`); anything else it cannot express makes the check Unknown before cvc5 sees it.
- **Optional.** cmake/KeelCvc5.cmake finds cvc5 through its CMake config (`CVC5_ROOT`; `KEEL_CVC5=AUTO|ON|OFF`). Without it, `cvc5_none.cpp` gives `make_cvc5_solver() == nullptr` and an empty version. CI uses the pinned static release 1.3.1, which `lane.sh deps` downloads and checks against its SHA-256.
- **In the engine.** `proof::Options::cross` is a second `SolverFactory`: each worker makes one of each, and every obligation with a query goes to both. The cache is written but not read, so both see everything. `Report::cross` counts agreement and undecided verdicts, and lists each disagreement. The prove pass turns any disagreement into an internal error (exit 3) that carries both verdicts and the query's SMT-LIB.
- **Choosing the solver.** `Toolchain::solver_named` gives a solver by name (z3, or cvc5 when built). keel.toml's `proof.solver` picks keel's own, for `keel prove` and `keel lsp` alike (`driver::solver_for`), and the cache keys carry its id, so the two solvers' proofs stay apart.

## 8. Laws

- **Cache transparency**: `prove(obls)` with a warm cache gives the same verdicts as with a cold cache.
- **Determinism**: the order of diagnostics does not depend on `-j`.
- **ISolver conformance**: every `ISolver` passes `tests/harness/smt_conformance.h`, a set of formulas with known verdicts (Liskov substitution). Z3 and cvc5 both do.
- **Solver agreement** (SMT-006): Z3 and cvc5 never give opposite verdicts on generated queries, quantifiers and bit-vectors included.

## 9. The logic IR (KEEL-030, `keel/logic.h`)

The language obligations are written in. It knows nothing about Keel and nothing about Z3: the VC generator builds it, every solver reads it, and the cache hashes it.

- **Sorts:** `Bool` and `Int` (mathematical integers, as keel-arith(7) and §6 of [Verification](07-verification.md) need). Further sorts (sequences, datatypes) arrive with the waves that need them.
- **Terms** are immutable, **hash-consed** nodes owned by a `Logic` table: one node per distinct term, so structural equality is pointer equality and sharing is free. A formula is a `Bool`-sorted term.
  - leaves: `true`, `false`, integer literals (128-bit, enough for every Keel constant and for `2^64`), and variables (name and sort)
  - Boolean: `not`, `and`, `or` (n-ary), `=>`, `iff`, `ite`
  - integer: `+`, `-`, `*` (n-ary where it is associative), unary `-`, `div` and `mod` (SMT-LIB's, Euclidean: the VC generator encodes Keel's truncating division with them)
  - comparison: `=`, `distinct`, `<`, `<=`
  - application of an uninterpreted function (name, argument sorts, result sort): spec functions
  - `forall` and `exists` over named, sorted binders, with optional trigger terms
- **Builders simplify only what is trivially true:**
  - `and(true, x) = x` and `and(false, ...) = false`; `or` dually
  - `not(not x) = x`
  - `true => x = x` and `x => true = true`
  - `t = t` is `true`, for the same node
  - comparisons between two literals are decided

  Nothing deeper: simplification is part of the trusted base, so it stays small enough to read.
- **Sort checking** is in the builders: a builder given the wrong sorts is a compiler bug (`KEEL_ASSERT`). A variable or function name used with two sorts is rejected by `well_formed(query)`, which every solver and the printer require.
- **A `Query`** is a list of assumptions and a goal. It is valid when the goal follows from the assumptions for every value of its free variables; solvers check `assumptions ∧ ¬goal` for unsatisfiability.
- **The SMT-LIB2 printer** writes a self-contained script: `(set-logic ALL)`, one `declare-fun` per free variable and function in name order, the assumptions, `(assert (not goal))`, `(check-sat)`. Any SMT-LIB solver can replay it (`keel prove --smt-out`, W2).
- **Normalization for hashing:**
  - free variables are renamed `v0, v1, ...` in order of first occurrence, and bound variables `b0, b1, ...` by binding position
  - the operands of commutative operators (`and`, `or`, `+`, `*`, `=`, `iff`, `distinct`) are sorted by a canonical key
  - nested `and`/`or` are flattened, and duplicate `and`/`or` operands are removed

  Alpha-equivalent queries normalize to the same node (LOGIC-002), normalizing twice changes nothing (LOGIC-001), and the result means the same as the input (LOGIC-003).
- **The evaluator** gives a term's value under an assignment of its free variables, with `forall`/`exists` decided over a small finite domain only when asked. It is the laws' oracle: it needs no solver, so it can check Z3's answers (SMT-001).

## 10. The solver interface as built (KEEL-031, `keel/smt.h`)

- **`ISolver::check(query, limits)`** returns `Valid`, `Invalid` with a model (a value for every free variable), or `Unknown` with a reason. An ill-formed query (`logic::well_formed`) is `Unknown` with `ill-formed: ...`, never a crash. `Limits` holds the timeout (default 2 s), an optional resource limit (deterministic, unlike time) and the random seed.
- **`make_z3_solver()`** builds the one backend, through Z3's **C API** rather than `z3++.h`. The compiler libraries build without exceptions (ADR-0010), and `z3++.h` then ignores errors silently. The C API reports through an error handler, which turns the first error of a check into `Unknown`.
- **A fresh Z3 context per check.** Nothing carries from one query to the next: no learned lemmas, no symbol clashes, the same answer for the same query (tested). Creating a context costs well under a millisecond. The cost of reusing one would be proof instability, the very thing section 6 guards against.
- **Binders become fresh constants**, so a free variable that shares a binder's name is never captured (a conformance case). Terms outside binders are translated once, however often they are shared.
- **The conformance suite** (`tests/harness/smt_conformance.h`, 56 queries) is what every solver must pass. It covers propositional logic, linear and nonlinear arithmetic, Euclidean `div`/`mod`, Keel's range facts, uninterpreted functions, quantifiers and triggers, and names the printer must quote. Invalid verdicts must come with a model the evaluator confirms.
- **Two laws hold the pieces to each other.** SMT-001: Z3's answers agree with the logic evaluator, an independent oracle. SMT-003: Z3 reading the printed SMT-LIB agrees with Z3 given the direct translation, so the printer (what `--smt-out` will write and other solvers will read) and the translator (what keel proves with) cannot drift apart.

## 11. Scheduling as built (KEEL-035)

- **`keel::ThreadPool`** (support.h) runs independent tasks on `n` workers. Each worker takes the next unstarted task in order, and the calling thread is worker 0. A worker runs one task at a time, so per-worker state needs no lock. With one worker, everything runs on the calling thread, in order.
- **`proof::prove(obligations, make, module, options)`** takes a `SolverFactory` instead of one solver. Each worker makes its own solver lazily, in its own thread, and only if it has an obligation to check (a V0011 for an unsupported construct needs none). Z3 is safe this way: every check builds its own context (section 10), and nothing is global.
- **Smallest first:** obligations are sorted by query size (distinct terms of the assumptions and goal), with ties by position, so the order is the same on every run.
- **The report is independent of `-j` and of timing (PROOF-002).**
  - Results are stored by obligation, and diagnostics are written in obligation order after every worker is done.
  - `--fail-fast` keeps its sequential meaning: the earliest failing obligation *in order* is the one reported, every obligation before it counts as proven, and every one after it as skipped.
  - In parallel this needs one atomic: the position of the earliest failure found so far. A worker does not start an obligation after it. One before it still runs, because it might fail earlier still. So everything before the final earliest failure has run, and the result is the sequential one.
- **`-j <n>`** (`-j4`, `-j=4`, `-j 4`): `n >= 1`. The default is the number of hardware threads.
- **Not yet:** `@timeout(ms)` on a function waits for attributes (W5, KEEL-083). Until then the timeout is per run (`--timeout`).

## 12. The proof cache as built (KEEL-038)

- **`IProofCache`** has `has(key)` and `put(key)`, and is safe to call from every worker at once. Two implementations: `MemoryCache` (a set under a mutex) and `DiskCache(dir)`.
- **On disk**, an entry is an *empty* file at `<dir>/<key[0..2]>/<key>`, with `dir` the run's `.keel/cache/proofs`.
  - Creating an empty file is writing it whole, so there is no partial entry to guard against, and two writers of one key make the same file. A first version wrote a temporary file and renamed it: that protected nothing, and it went.
  - A directory that cannot be written is no cache at all, never an error.
- **The key:** `cache_key(query, solver_id)` is the SHA-256 (`keel::sha256_hex`, support, checked against the NIST vectors) of `keel-proof-cache 1`, the solver id and the SMT-LIB of the **normalized** query (section 9).
  - Normalization makes alpha-equivalent queries one key, so an unchanged function's obligations hit after an edit elsewhere, whatever numbering the VC generator gave its variables.
  - The driver's solver id is `keel <version>, z3 <version>`. A new Z3 version starts afresh. So does a new keel, which matters because a keel with a cache bug must not poison later releases' caches: mutation testing showed how lasting a poisoned entry is (DEVLOG, KEEL-038).
  - The timeout is not in the key: a proof holds at any timeout.
- **In `prove()`**, a worker computes the key (normalizing into its own logic table) and asks the cache before making a solver. A hit counts as proven (`Report::cached`), and a proof is `put`.
  - A run the cache answers whole creates no solver at all, which is what makes a warm run fast: 16 to 25 ms for the examples, against 45 to 50 ms cold.
  - Failures, timeouts and unsupported constructs are never stored (PROOF-001).
- **`--no-cache`** passes no cache, so nothing is read or written.
- **Not yet:** cache statistics are counted (`Report::cached`) for `--timings`, which is KEEL-039.

## 13. Introspection as built (KEEL-039)

- **What the engine records:**
  - Every obligation records `path_from`/`path_to`: the slice of its assumptions that is the path (requires, branch conditions, invariants, earlier goals), between the shared facts and the counterexample probes.
  - The report's `outcomes` give each obligation's `Status` (proven, cached, failed, unknown, unsupported, not tried) and solving time, in obligation order.
  - The prove pass keeps the obligations and the report in the `CompilerContext`, and the driver reads them after the usual output.
- **`logic::to_keel(term)`** prints a term in Keel-like infix with only the parentheses precedence needs.
  - Array reads read `a[i]` and lengths `a.len`.
  - Keel's truncating division is recognised in the exact shape `trunc_div` builds (`ite(<signs agree>, div(|a|, |b|), -div(|a|, |b|))`) and printed `a / b`. A bare Euclidean `div`/`mod` keeps its name, because it is not Keel's `/`.
  - This is display only: queries are unchanged.
- **`--explain f`** prints each obligation of `f` with its code, place, status, goal and path, human or JSON (one object per line, after the diagnostics stream).
- **`--timings`** prints, on stderr, the totals (summed solving time, cache hits) and the 10 slowest solved obligations.
- **`--smt-out dir`** writes `to_smtlib(query)` for each obligation with a query, after `(set-option :timeout <ms>)` and comment lines that name the obligation and record keel's own verdict (`; keel: unsat (proven)`).
- **The `smt-replay` tests** (`tests/smt-replay/`, registered when CMake finds a `z3` binary) replay every file the proof corpus produces, 605 queries, and require z3's answer to equal keel's. That is the printer-versus-translator agreement of SMT-003, checked end to end on real obligations.

## 14. Evidence of soundness and strength (KEEL-044)

- **`tests/proofs/must_pass/`**: 33 programs that must prove (loops, arrays, quantifiers, termination, paths, built-ins). Each is also a determinism, cache and smt-replay input.
- **`tests/proofs/must_fail/`**: at least one program per V-code (V0012 and V0013 XFAIL on KEEL-040 and KEEL-041), each pinned to the exact code and place, plus soundness traps (`loops-soundness.kl`, `arrays-soundness.kl`, `mut-argument.kl`): asserts that one unsound shortcut in the VC generator would prove.
- **Mutation testing** (`tools/mutate/keel_mutate.py`, the `proofs` lane: [Testing Strategy §6.4](../04-testing-strategy.md)) is the converse check. must_fail shows the generator does not prove false things; mutation shows the specs and the generator together notice a changed program. It works on tokens from `keel check --dump-tokens`, so it never mutates inside comments or strings, and it scores only functions with an `ensures`.
- **What the survivors taught:** almost all are *equivalent* (ties, overwritten initial values, redundant invariants). The *weak* ones are specs that cannot be exact yet: a recursive spec fn in a loop invariant does not survive fuel-1 expansion ([Q-15](../../living/OPEN_QUESTIONS.md)), so `digits` and `grid_sum` state bounds rather than exact values until KEEL-041.

## 15. As built: one query, printed and solved (KEEL-092)

The query keel solves through the Z3 API and the SMT-LIB that `--smt-out` prints must be the same query, since smt-replay checks the printed one against the `z3` binary. They were not: quantifiers went to the API with weight 0, while the printed text means weight 1, Z3's default. Weight 0 makes every instance free, so chains of instances are never held back. Heap sort's proofs, instant in `z3`, timed out in keel (BUG-0049). Quantifiers now have weight 1 in both.

## 16. As built: bit-vectors in the logic IR (KEEL-088)

- **Sorts and terms.** `Sort::Bv` is a bit-vector of the node's `width`, from 1 to `kMaxBvWidth` (127, so every value fits an `Int128`); binders carry a width too. A literal holds its value modulo 2^width (`bv_lit`), and `bv_var` makes a variable.
- **One operator, `Op::BvApp`,** is an interpreted bit-vector function named by its SMT-LIB symbol: `bvand` ... `bvashr`, the comparisons `bvult` `bvule` `bvslt` `bvsle`, and the indexed `(_ zero_extend k)`, `(_ sign_extend k)` and `(_ extract h l)`.
  - Its result width follows from the name (`result_width`). A function of literals is folded, as the integer builders fold.
  - Eq, Ite and Distinct take bit-vectors as they are.
  - One operator, rather than one per function, means the printer, the normalizer, the evaluator and the Z3 translation each have one case and a table.
- **Around it:**
  - `well_formed` refuses a name at two widths, and an uninterpreted function of bit-vectors: spec functions are expanded in bit-vector proofs, never uninterpreted.
  - `sort_text` prints `(_ BitVec w)`, and a literal prints as `(_ bvV w)`.
  - The normal form keeps each variable's width and puts it in the key.
  - `evaluate` computes every function with unsigned 128-bit arithmetic masked to the width, with SMT-LIB's division by zero.
  - smt.cpp maps each name to its `Z3_mk_bv*`, and reads a model's bit-vector as its unsigned value. `proof::render` shows a signed type's value as the bits' two's complement.
- **Law SMT-005:** on random bit-vector terms with every function and width changes, Z3 proves each term equal to `evaluate`'s value at the variables' values, both through the API and through the printed SMT-LIB. The evaluator, the translation and the printer therefore agree.
