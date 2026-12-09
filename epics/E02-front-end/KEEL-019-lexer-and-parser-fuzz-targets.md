---
title: "KEEL-019: Lexer and parser fuzz targets"
section: tickets
summary: "libFuzzer targets for lex and parse with seed corpora from examples/ and tests/."
---

# KEEL-019: Lexer and parser fuzz targets

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.4 Trust the prover |
| Story | US-02.1: as a Keel programmer, I want clear syntax errors that point at the exact token, so that I fix typos instantly |
| Depends on | [KEEL-009](../E01-foundations/KEEL-009-fuzzing-scaffolding.md), [KEEL-016](KEEL-016-syntax-loops-arrays-ranges-quantifiers.md) |
| Status | Done (24 h gate accruing) |

## Summary

libFuzzer targets for lex and parse with seed corpora from examples/ and tests/.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] fuzz_lex target (done early in KEEL-010: `tests/fuzz/lex/`, LEX-001/002/003 via the shared oracle; in the nightly matrix)
- [x] fuzz_parse target (done early in KEEL-012: `tests/fuzz/parse/`, PARSE-002/003/004 via the shared oracle; in the nightly matrix)
- [x] Seed corpus: generated for lex and parse from examples, manual and regress inputs, with a keyword dictionary (`tools/fuzz/seed_corpus.py`, FUZZ-003)
- [x] Nightly run, crashes auto-filed (`lane.sh report_crash`, one issue per distinct input, FUZZ-002)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- 24h cumulative fuzzing with no crashes before W2 exit
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: totality of lex and parse

## Outcome

- **fuzz_lex and fuzz_parse:** unchanged targets, now with 232 generated seeds each and a dictionary read from the lexer's tables. `fuzz_seeds_are_current` keeps both up to date.
- **Crash filing:**
  - a failed nightly or long run files one `fuzz-crash` issue per distinct input, with its hash, a preview and the reproduce command
  - a recurring input gets a comment on its open issue
  - a failure with no input gets its own issue
  - `fuzz_crash_filing` tests all three against a fake gh
- **Long runs:** `fuzz-long.yml` fuzzes one target for up to 330 minutes. CI-003 and CI-004 were extended for it and for issue filing, each with negative checks.
- **Acceptance (24 h cumulative, no crashes):** **not yet met.**
  - 20 minutes each locally: 2.82M lex and 1.38M parse runs, no crash or law violation.
  - The rest accrues through `fuzz-long.yml`, about five runs per target.
  - Hours are logged in the DEVLOG, and the gate is checked at W2 exit.
- **Laws:** FUZZ-002 and FUZZ-003 are new (mutations Z1 to Z6, all caught).

