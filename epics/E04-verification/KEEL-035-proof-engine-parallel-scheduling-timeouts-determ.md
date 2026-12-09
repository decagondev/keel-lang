---
title: "KEEL-035: Proof engine: parallel scheduling, timeouts, determinism"
section: tickets
summary: "ThreadPool with one solver per worker, smallest-first ordering, timeouts as V0011, deterministic output."
---

# KEEL-035: Proof engine: parallel scheduling, timeouts, determinism

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.3 Fast, explainable proofs |
| Story | US-04.4: as an AI agent, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop |
| Depends on | [KEEL-032](KEEL-032-vc-generation-straight-line-code-requires-ensure.md) |
| Status | Done |

## Summary

ThreadPool with one solver per worker, smallest-first ordering, timeouts as V0011, deterministic output.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-prove(1)](../../manual/keel-prove.1.md)

## Subtasks

- [x] ThreadPool
- [x] Per-worker solver contexts
- [x] Ordering by formula size
- [x] Timeout handling → V0011
- [x] --fail-fast, -j
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Output identical for -j1 and -j16 on the corpus
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: determinism across -j

## Outcome

- **Manual first:** keel-prove(1): what W2 proves, a Scheduling paragraph (workers, smallest first, deterministic output, `--fail-fast` in source order), and `-j <n>` / `-j<n>`.
- **ThreadPool:** `keel::ThreadPool` in support (Threads::Threads linked through the library's EXTERNAL). The calling thread is worker 0, and a worker runs one task at a time. Law POOL-001.
- **Per-worker solver contexts:** `proof::prove` takes a `SolverFactory`. Each worker makes its own solver lazily, in its thread, and none for unsupported constructs. Z3 builds a fresh context per check, with no global state.
- **Ordering by formula size:** obligations sorted by query size (distinct terms), ties by position.
- **Timeout handling → V0011:** unchanged from KEEL-031/032, and kept: a timeout is Unknown, reported as V0011 with the solver's reason (`tests/proofs/must_fail/V0011-timeout.kl`). Per-function `@timeout` waits for attributes (W5).
- **--fail-fast, -j:**
  - `-j4`, `-j=4` and `-j 4` all work; `n >= 1`, default the hardware threads
  - `--fail-fast` reports the earliest failure in source order, with the sequential counts, at any `-j`
  - a driver test counts the solvers made per `-j`
- **Acceptance:** output identical for -j1 and -j16 on the corpus: `tests/proofs/determinism-{must_pass,must_fail,inputs}.ktest` cover every corpus file in 4 option sets (108 runs, split in three to stay within ktest's per-command limit under load).
- **Law:** PROOF-002 (determinism across `-j`) from Stated to Tested.
- **Mutations:** P1 to P9, all caught. The first run had a red baseline (a stale driver test), so the runners now gate on a green baseline.
