---
title: "KEEL-088: @bitvector proof mode"
section: tickets
summary: "Exact bit-vector encoding for functions that need precise bit reasoning."
---

# KEEL-088: @bitvector proof mode

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.2 Hardware control |
| Story | US-07.1: as an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels |
| Depends on | [KEEL-037](../E04-verification/KEEL-037-arrays-slices-bounds-and-quantifiers.md) |
| Status | Done |

## Summary

Exact bit-vector encoding for functions that need precise bit reasoning.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-proving(7)](../../manual/keel-proving.7.md)

## Subtasks

- [x] BV encoding path in logic IR
- [x] Mixed Int/BV boundaries
- [x] Examples: bit tricks, flags
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Popcount and alignment helpers prove
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-24. **Popcount and alignment helpers prove** under `@bitvector`: `proofs/must_pass/bitvector.kl`, 43 obligations in under a second.

- **BV encoding path in the logic IR:** a `Bv` sort with widths up to 127, `BvApp` over SMT-LIB's bit-vector functions, folding, extend and extract, through printer, normalizer, evaluator and Z3. Law SMT-005 checks evaluator, Z3 and the printed SMT-LIB agree.
- **Mixed Int/BV boundaries:** contract `int`s are exact wide bit-vectors, their width from intervals over the values they are built from. The `bv2nat` mixed encoding was tried first and Z3 did not finish. So an `int` is allowed in a `@bitvector` function exactly when it is bounded (V0011 otherwise), a refinement of "integers and bools".
- **Examples:** popcount (bit sum, 64 from two 32s, a loop), is_aligned, align_up, align_down, flags, a branch-free abs, an average with a ghost `int`, and callers in both modes.
- **Mutation testing:** 33 mutants, all caught; five survived the first run and got tests (see the DEVLOG).
- **Not done here:** an `int` ghost's counterexample value is shown as raw bits; 64-bit `%` and long bit sums are slow (keel-proving(7) has a cost note).
