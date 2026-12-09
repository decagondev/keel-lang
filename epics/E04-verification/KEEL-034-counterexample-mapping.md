---
title: "KEEL-034: Counterexample mapping"
section: tickets
summary: "Map solver models back to source variables and print them in source types."
---

# KEEL-034: Counterexample mapping

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.4 Prove safety |
| Story | US-04.3: as a Keel programmer, I want a counterexample when a proof fails, so that I see the input that breaks my code |
| Depends on | [KEEL-033](KEEL-033-safety-obligations-overflow-division-casts-shift.md) |
| Status | Done |

## Summary

Map solver models back to source variables and print them in source types.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-proving(7)](../../manual/keel-proving.7.md)

## Subtasks

- [x] SourceVar tracking through passification
- [x] Value rendering per type
- [x] Human and JSON rendering of counterexamples
- [x] Pick the failing-path values only
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- V0003 on add shows `a = 4294967295, b = 1` or similar valid witness
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: every reported counterexample, replayed by an interpreter, violates the obligation (property, W2)

## Outcome

- **SourceVar tracking through passification:** each obligation records the source variables in scope at their current versions (`x` is `x@2` after two assignments).
- **Value rendering per type:** integers as decimal Keel literals in their own type's range, Booleans as `true`/`false`. Other types are not representable in W1, so they never appear.
- **Human and JSON rendering:** `= counterexample: a = 1, b = 4294967295` in human output, and the `counterexample` object of keel-diagnostics(5) in source order. Golden: `tests/proofs/counterexamples.ktest`.
- **Pick the failing-path values only:** a variable is listed when the goal or the path mentions it, directly or through the definitions of those it mentions.
- **Acceptance:** V0003 on `add` without its requires shows `a = 1, b = 4294967295`, a valid witness.
- **Law:** CEX-001, Tested in W1 (each listed state in the golden checked by hand, and SMT-001 for models). The replay-by-interpreter property is W2, as the ticket says.
