---
title: "KEEL-060: keel test: test blocks"
section: tickets
summary: "`test name { ... }` blocks with run-time `expect(cond)`, run after proving."
---

# KEEL-060: keel test: test blocks

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.4 Run data programs |
| Story | US-05.4: as a Keel programmer, I want built-in test blocks, so that I have smoke tests next to my code |
| Depends on | [KEEL-057](KEEL-057-c-backend-structs-enums-match.md) |
| Status | Done |

## Summary

`test "name" { ... }` blocks with run-time `expect(cond)`, run after proving.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-test(1)](../../manual/keel-test.1.md)

## Subtasks

- [x] Parse/typecheck test blocks
- [x] Test harness main generation
- [x] Filter by name
- [x] Output summary and exit codes
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `keel test` on ring example passes and reports counts
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done. `keel test examples/ring.kl` proves the ring, runs its test block and prints `1 test: 1 passed, 0 failed` (`run/ring-test.ktest`).

- Test blocks are proven like functions; `expect` is assumed after it (architecture 07 §19).
- One harness program per run; each test under `setjmp`, so a failed `expect` or a panic fails only its test (architecture 09 §12).
- The filter is a substring of the name; the summary counts what the filter left out; exit 1 when a test failed (TEST-001).
- Found on the way: BUG-0033, package names that mangled into the runtime's names.
