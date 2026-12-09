---
title: "KEEL-009: Fuzzing scaffolding"
section: tickets
summary: "libFuzzer build preset and a template target; corpora under tests/fuzz/."
---

# KEEL-009: Fuzzing scaffolding

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.3 Test harness |
| Story | US-01.2: as a maintainer, I want CI to run every test lane on every PR, so that regressions never reach main |
| Depends on | [KEEL-001](KEEL-001-repository-skeleton-and-cmake-presets.md) |
| Status | Done |

## Summary

libFuzzer build preset and a template target; corpora under tests/fuzz/.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] `fuzz` preset (clang, -fsanitize=fuzzer,address)
- [x] Template fuzz target
- [x] Nightly CI job (10 min per target)
- [x] Crash triage instructions in BUGS_AND_MITIGATIONS
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **`fuzz` preset** (Clang, `-fsanitize=fuzzer,address,undefined`; the libraries are built with `fuzzer-no-link` for coverage).
- **Template target:** `tests/fuzz/source_map/` (SUP-003, SUP-004 on arbitrary bytes). A second target, `diag_render` (DIAG-004, DIAG-006), proves the template generalizes.
- **Nightly:** `.github/workflows/nightly.yml` runs 10 minutes per target and uploads crashes as artifacts. It passes the workflow guardrails, and CI-003 now has a 30-minute budget for schedule-only workflows.
- **Triage:** "Fuzz crash triage" in BUGS_AND_MITIGATIONS: reproduce, minimize, commit to `regressions/`, fix, record.
- **Beyond the ticket:** every non-fuzz build replays corpora and regressions as `fuzz_replay_<target>` (FUZZ-001).
- **Acceptance:** `source_map` ran 61 s, 0.9 to 1.3 M executions, no crash. `diag_render` ran 61 s, about 0.5 M executions, no crash.
- **Mutations:** F1 (stray continuation byte at line start) caught by the committed corpus. F2 (DEL leaks to the terminal) found by the fuzzer within a few executions, minimized to 1 byte and kept as `regressions/del-0x7f-reaches-terminal`. F3 (empty replay) exits 1. Two CI-003 budget mutations caught.
- **Found on the way:** BUG-0012 (fuzz targets compiled assertions out).

## Acceptance criteria

- Template target runs 60 s locally without crashes
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
