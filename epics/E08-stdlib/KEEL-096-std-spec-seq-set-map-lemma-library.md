---
title: "KEEL-096: std.spec: seq, set, map lemma library"
section: tickets
summary: "Ghost-only mathematical collections and the lemmas people need repeatedly."
---

# KEEL-096: std.spec: seq, set, map lemma library

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.2 Specs and laws |
| Story | US-08.2: as a Keel programmer, I want verified collections and algorithms, so that my code inherits their guarantees |
| Depends on | [KEEL-041](../E04-verification/KEEL-041-spec-fn-laws-lemmas-ghost-code-opacity.md) |
| Status | Done |

## Summary

Ghost-only mathematical collections and the lemmas people need repeatedly.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.spec(3)](../../manual/std.spec.3.md)

## Subtasks

- [x] Manual first: std.spec(3)
- [x] seq ops: len, index, update, slice, concat
- [x] Common lemmas (sortedness, permutation)
- [x] set/map basics
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Lemmas proven; used by std.slice
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **seq, set and map** are real types with every operation std.spec(3) lists, typed, lowered and encoded (architecture 05 §7b, 07 §16), and equality is by elements.
- **std.spec is Keel** (`std/spec.kl`), embedded in keel and loaded when imported: `sorted`, `sum`, `count`, `is_permutation`, and the lemmas `sorted_sub`, `perm_trans` and `sum_split` (by induction), all proven.
- **Acceptance:** the lemmas are proven (STD-001). "Used by std.slice" is met when std.slice exists: KEEL-092, W4.
- **Changed for the lemmas:** an `if` join keeps a branch's facts under its condition. A `match` join does not yet: Q-16.
- **Tests:**
  - `proofs/must_pass/collections.kl` and `proofs/must_fail/collections-soundness.kl` (9 traps, including the join);
  - `regress/types/data/spec-types.kl`;
  - every W3 manual example passes (keel-spec(7)'s false `reverse_twice` was replaced).
- **Mutation:** 26 mutants of the checker, validator, modes, parser, driver, resolver and prover: all caught.
- **Ledger:** COLL-001 and STD-001 are new.

