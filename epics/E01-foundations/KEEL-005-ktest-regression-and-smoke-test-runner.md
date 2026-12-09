---
title: "KEEL-005: ktest: regression and smoke test runner"
section: tickets
summary: "A small C++ lit-style runner: each test file carries `// RUN:` and `// EXPECT:` directives; supports expected diagnostics, expected stdout and exit co"
---

# KEEL-005: ktest: regression and smoke test runner

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.3 Test harness |
| Story | US-01.2: as a maintainer, I want CI to run every test lane on every PR, so that regressions never reach main |
| Depends on | [KEEL-001](KEEL-001-repository-skeleton-and-cmake-presets.md) |
| Status | **Done** (2026-11-17) |

## Summary

A small C++ lit-style runner: each test file carries `// RUN:` and `// EXPECT:` directives; supports expected diagnostics, expected stdout and exit codes.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-test(1)](../../manual/keel-test.1.md): now points to ktest(1)
- [ktest(1)](../../manual/ktest.1.md): new; the runner's full specification

## Subtasks

- [x] Directive parser: RUN, EXPECT-CODE, EXPECT-OUT, EXPECT-EXIT, XFAIL
- [x] Parallel execution
- [x] Diff output on mismatch
- [x] `--update` to rewrite golden output deliberately
- [x] tests/smoke and tests/regress layout
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first:** ktest(1) was written before the code. keel-test(1) documents the user-facing `keel test`, so it links to ktest(1) rather than describing an internal tool. Testing Strategy §4 now points to ktest(1) as the single source.
- **`ctest -L smoke` and `ctest -L regress` both work.** Every `.kl`/`.ktest` file under `tests/smoke/` and `tests/regress/` is its own ctest test. The three diagnostics goldens moved to `tests/regress/diag/` and `compare_golden.cmake` was retired.
- **A failing test shows a unified diff:** verified by fixtures `fail_out` and `fail_out_file` (`--- expected`, `+++ actual`).
- **Self-test:** `ktest_self_test` (Python, independent of ktest) checks 21 fixtures plus directory search, determinism under `-j`, and `--update`. 12 planted bugs in ktest were all caught. One survived at first (K9, BUG-0008). The documented command was run and found broken (BUG-0009), which is now fixed and has a hint in ktest.
- **Totals:** 88 tests pass on GCC dev and release, Clang dev, and Clang ASan/UBSan. clang-tidy and format are clean. `parse`, `evaluate` and `main` were split to meet the ≤ 60-line function rule.

## Acceptance criteria

- `ctest -L smoke` and `ctest -L regress` both work
- Failing test shows a unified diff
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Smoke: runner tests itself on fixtures
