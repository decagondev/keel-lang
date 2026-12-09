---
title: "KEEL-103: keel explain and the errors manual"
section: tickets
summary: "Every diagnostic code has a manual section; `keel explain CODE` prints it."
---

# KEEL-103: keel explain and the errors manual

| Field | Value |
|---|---|
| Epic | [E09 Developer Tooling](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.3 Fast, explainable proofs |
| Story | US-09.4: as a Keel programmer, I want `keel explain CODE`, so that every error teaches me something |
| Depends on | [KEEL-004](../E01-foundations/KEEL-004-diag-diagnostic-diagsink-human-and-json-renderer.md) |
| Status | Done |

## Summary

Every diagnostic code has a manual section; `keel explain CODE` prints it.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-explain(1)](../../manual/keel-explain.1.md)
- [keel-errors(7)](../../manual/keel-errors.7.md)

## Subtasks

- [x] Manual first: keel-explain(1)
- [x] Embed keel-errors(7) into the binary at build time
- [x] Test: every registered code has a section (already enforced by DIAG-003 / `diag_code_table_matches_manual`, KEEL-004; this ticket adds `keel explain` itself)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Missing section for any code fails CI
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:** keel-explain(1) gets DESCRIPTION (plain text, any case, did-you-mean), OPTIONS (`--diag=json`), a real example, and EXIT STATUS. The first draft's suggestion example was wrong, and was replaced with real ones.
- **Embed keel-errors(7) into the binary at build time:**
  - configure_file into a raw string (`errors_manual.cpp.in`), with the manual as a configure dependency
  - `error_entry()` turns a section into plain text
- **Test: every registered code has a section:**
  - `driver/keel explain: every registered code has an entry, in the binary` runs `keel explain` on every code in `all_codes()`, beside DIAG-003's table check
  - the golden `tests/regress/explain/explain.ktest`
  - unit tests on crafted text (links, last entry, prefixes)
- **Acceptance:** a missing section for any code fails CI, through DIAG-003 and the test above.
- **Found:** BUG-0028 (a libz3 leak under LSan when loaded), suppressed for libz3 only.
- **Mutations:** Y1 to Y6, all caught.
