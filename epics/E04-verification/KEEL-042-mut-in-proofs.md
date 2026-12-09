---
title: "KEEL-042: &mut in proofs"
section: tickets
summary: "Model `&T` as values and `&mut T` as pre/post values; call-site havoc of &mut args only."
---

# KEEL-042: &mut in proofs

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.1 Borrow checker |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-072](../E06-ownership/KEEL-072-borrow-checking-with-second-class-references.md), [KEEL-041](KEEL-041-spec-fn-laws-lemmas-ghost-code-opacity.md) |
| Status | Done |

## Summary

Model `&T` as values and `&mut T` as pre/post values; call-site havoc of &mut args only.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-ownership(7)](../../manual/keel-ownership.7.md)
- [keel-contracts(7)](../../manual/keel-contracts.7.md)

## Subtasks

- [x] old(*p) support
- [x] Call rule for &mut args
- [x] Field-level &mut (disjoint places)
- [x] must_pass/must_fail additions
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- swap and inc examples prove
- Callers keep facts about non-&mut args across calls
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done.

- **Acceptance:** swap and inc prove, and a caller keeps what it knows of everything no `&mut` reaches (`must_pass/references.kl`).
- **Already there from W3:** `old(*p)`, the call rule and field-level `&mut` (KEEL-040, KEEL-057).
- **New:** writes through reference variables, exact where the borrowed place can be named and forgetting otherwise (architecture 07 §20). Still V0011: an assignment through a place with no local at its root (`*pick(&mut p) = 9`).
- **Found and fixed:** two false proofs, BUG-0035 (a `&mut` inside an argument) and BUG-0036 (a `&mut` call in a loop).
