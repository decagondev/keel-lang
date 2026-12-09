---
title: "KEEL-039: --explain, --timings, --smt-out"
section: tickets
summary: "Introspection for humans and agents."
---

# KEEL-039: --explain, --timings, --smt-out

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.3 Fast, explainable proofs |
| Story | US-04.4: as an AI agent, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop |
| Depends on | [KEEL-035](KEEL-035-proof-engine-parallel-scheduling-timeouts-determ.md) |
| Status | Done |

## Summary

Introspection for humans and agents.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-prove(1)](../../manual/keel-prove.1.md)
- [keel-proving(7)](../../manual/keel-proving.7.md)

## Subtasks

- [x] --explain fn: list obligations, status, assumptions
- [x] --timings: slowest 10, totals
- [x] --smt-out dir: standalone .smt2 per obligation
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Every .smt2 emitted replays with `z3` to the same verdict
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:**
  - keel-prove(1) gets EXPLAIN, TIMINGS and SMT OUTPUT sections; the three options are no longer marked W2; the examples are real output
  - keel-proving(7) TOOLS gets "Reading `--explain`"
- **--explain fn: list obligations, status, assumptions:**
  - each obligation of `fn` in order: code, place, status (proven, proven (cached), failed, unknown, not supported yet, not tried), goal, and the path's assumptions
  - printed in Keel syntax by `logic::to_keel`, with `a[i]`, `a.len` and `a / b` reconstructed
  - an unsupported obligation says `why:`; a name that is not a function exits 2
  - JSON with `--diag=json`
  - golden: `tests/regress/prove/explain.ktest`
- **--timings: slowest 10, totals:** on stderr: obligations, summed solving time and cache hits, then the 10 slowest solved. Tested for structure, with a warm run all from the cache.
- **--smt-out dir: standalone .smt2 per obligation:** `<n>-<function>-<code>.smt2` for each obligation with a query, after keel's timeout, with comments naming it and keel's verdict.
- **Acceptance:** every .smt2 emitted replays with `z3` to the same verdict. `tests/smt-replay/` checks all 381 queries of the proof corpus (SMTOUT-001).
- **Laws:** SMTOUT-001 and EXPLAIN-001.
- **Mutations:** X1 to X8, all caught.
