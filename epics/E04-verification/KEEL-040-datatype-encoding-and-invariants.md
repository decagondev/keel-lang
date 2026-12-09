---
title: "KEEL-040: Datatype encoding and invariants"
section: tickets
summary: "Structs and enums as SMT datatypes; struct invariants and refinements assumed on read, required on write."
---

# KEEL-040: Datatype encoding and invariants

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.2 Specs and laws |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-026](../E03-semantics/KEEL-026-types-structs-enums-match-refinements.md), [KEEL-037](KEEL-037-arrays-slices-bounds-and-quantifiers.md) |
| Status | Done |

## Summary

Structs and enums as SMT datatypes; struct invariants and refinements assumed on read, required on write.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-types(7)](../../manual/keel-types.7.md)
- [keel-contracts(7)](../../manual/keel-contracts.7.md)

## Subtasks

- [x] Datatype declarations in logic IR
- [x] match → testers/selectors
- [x] Invariant assume/assert points
- [x] V0012 must_fail tests
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ring buffer with invariant proves
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Encoding:** struct and enum values are `Int` handles with uninterpreted field, variant-number and payload functions (architecture 07 §14), not SMT datatypes. The first subtask is done that way: the logic IR needs no new sort, and field-by-field equality gives what datatype injectivity would. "Testers and selectors" are the tag and payload functions; `match` is an `if` chain over them.
- **Writes through `&mut` parameters** prove (`self.head = 0`, `*p = v`); other references stay V0011 (KEEL-042).
- **V0012:** struct invariants and refinements are proven at every place a value flows in and assumed where one comes from; a `&mut self` method may break its struct's invariant until it returns.
- **Counterexamples** show struct and enum values.
- **Acceptance:** `examples/ring.kl` proves except its test block (KEEL-060), and `examples/bitmap_alloc.kl` proves (`proofs/examples.ktest`).
- **Tests:**
  - must_pass: `structs`, `methods`, `enums`, `refinements`.
  - must_fail: `struct-invariants`, `refinements`, `datatypes-soundness`.
  - `V0012-type-invariant` without its XFAIL, `V0011-unsupported` updated.
  - `regress/prove/datatypes-proved.kl` (was `data-deferred.kl`).
  - `proofs/datatype-counterexample.ktest`.
- **Mutation:**
  - 38 mutants of the VC and the renderer: 36 caught, 2 equivalent (V31, V36).
  - The proofs lane: 98.1%.
- **Ledger:** DATA-002 and INV-001 are new; DATA-001, VC-001, CEX-001 and PROOF-001 are updated.
- **Found on the way:** `old()` lost a `match` pattern's variables inside `ensures` (`bitmap_alloc.kl`). They are now bound variables, like a quantifier's.

