---
title: "KEEL-059: --paranoid build mode"
section: tickets
summary: "Keep overflow/bounds/assert checks as run-time traps in addition to proofs."
---

# KEEL-059: --paranoid build mode

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.4 Run data programs |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-057](KEEL-057-c-backend-structs-enums-match.md) |
| Status | Done |

## Summary

Keep overflow/bounds/assert checks as run-time traps in addition to proofs.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-build(1)](../../manual/keel-build.1.md)

## Subtasks

- [x] Trap emission per obligation kind
- [x] keel_panic messages with source location
- [x] Regress: paranoid and normal produce same output on valid programs
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Paranoid binaries trap on deliberately-unsound trusted code
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done, with the acceptance moved in part to W5.

- keel-build(1) PARANOID is the contract: overflow, bounds, division, casts, shifts and the asserts C computes exactly are checked at run time; a failure is `panic: <what> at <file>:<line>:<col>`, exit 101 (Q-03: trap).
- "Paranoid and normal produce the same output on valid programs" holds over the whole run corpus: `run_matrix.sh` builds every program both ways (PARANOID-001).
- **Acceptance, in part:** paranoid binaries trap on deliberately unsound code, here unproven programs built through cgendump (`run/paranoid.ktest`), since `trusted fn` is W5. KEEL-080 carries "trusted code" itself.
- Mutation testing: 24 of 25 caught, one equivalent.
