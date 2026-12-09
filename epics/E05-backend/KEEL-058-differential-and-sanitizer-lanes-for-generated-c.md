---
title: "KEEL-058: Differential and sanitizer lanes for generated C"
section: tickets
summary: "Run every runnable test at -O0/-O2 with gcc and clang, and under UBSan/ASan."
---

# KEEL-058: Differential and sanitizer lanes for generated C

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.4 Trust the prover |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-056](KEEL-056-c-backend-loops-arrays-slices.md), [KEEL-005](../E01-foundations/KEEL-005-ktest-regression-and-smoke-test-runner.md) |
| Status | Done |

## Summary

Run every runnable test at -O0/-O2 with gcc and clang, and under UBSan/ASan.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] tests/regress/run/ with expected output
- [x] Compiler matrix in ktest
- [x] Sanitizer build of generated C
- [x] CI lane `codegen`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Zero sanitizer findings on the run corpus
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: generated C is UB-free on all test inputs (empirical)

## Outcome

- **The run corpus is `tests/run/`** (not `tests/regress/run/`: it has been since KEEL-052), 13 programs with expected output, plus `tests/run/unproven/` for codegen ahead of the prover.
- **The compiler matrix** is `tests/run/run_matrix.sh`, which ktest runs for each program. It runs `keel run` (debug and release), then builds the emitted C with gcc and clang at -O0, -O1 and -O2, all `-Wall -Wextra -Werror -pedantic`, and every build must print the same thing.
- **Sanitizer builds:** gcc and clang with ASan and UBSan at -O0 and -O2, `-fno-sanitize-recover=all`. Zero findings on the corpus.
- **CI lane `codegen`:** `tools/ci/lane.sh codegen <preset>`, in every build job, with gcc and clang required under `KEEL_CI=1`. Architecture: [09 §6](../../docs/architecture/09-codegen.md).
- **Laws:** CG-001 (no UB) and CG-002 (same output everywhere) now name every corpus program and six harness tests, one per defect the matrix must catch. Mutations: R1 to R7 of the script, 6 caught and R4 equivalent.
