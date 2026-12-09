---
title: "KEEL-091: std.num and std.mem"
section: tickets
summary: "checked/wrapping/saturating arithmetic, trunc, min/max, swap/replace/take."
---

# KEEL-091: std.num and std.mem

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.4 Verified std algorithms |
| Story | US-08.1: as a Keel programmer, I want every std function to carry a contract, so that I never read std source to know what it does |
| Depends on | [KEEL-027](../E03-semantics/KEEL-027-generics-and-monomorphization.md) |
| Status | Done |

## Summary

checked/wrapping/saturating arithmetic, trunc, min/max, swap/replace/take.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.num(3)](../../manual/std.num.3.md)
- [std.mem(3)](../../manual/std.mem.3.md)

## Subtasks

- [x] Manual first
- [x] Generic over integer types
- [x] Prove contracts
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- All proven, 0 trusted
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-22. All proven, 0 trusted.

- **std.num** (std.num(3)): `checked_add`/`sub`/`mul`/`div`, `saturating_add`/`sub`/`mul`, `trunc`, `pow2`, `is_pow2`, `align_up`, and `leading_zeros`, `trailing_zeros` and `count_ones`. Each is generic over `T: Int`, written in Keel, and proven at every type it is used at. `must_pass/num.kl` and `num-signed.kl` use all of them at all ten integer types (1683 obligations), and `must_fail/num-mem.kl` holds 9 traps.
- **std.mem** (std.mem(3)): `swap`, `replace` and `drop`, in Keel, made possible by the refill rule.
- **Scope differences from the summary,** as decided with the project lead:
  - Wrapping arithmetic stays the `+% -% *%` operators (keel-arith(7)), and min/max stay std.core's.
  - `take` waits for `Default`.
  - `size_of`/`align_of` wait for layout (W5).
- **New language rules:**
  - The `Int` bound (keel-generics(7) BOUNDS).
  - The refill rule (keel-ownership(7) MOVES).
- **Compiler changes it needed:**
  - Laws are assumed only where an obligation reaches them (architecture 07 section 24).
  - cgen folds comparisons of an unsigned value with 0 (09 section 15).
- **Bugs found and fixed:** BUG-0042, BUG-0043 and BUG-0044.
- **Ledger:** NUM-001, NUM-002, MOVE-002, VC-005 and CG-004.
- **Mutation testing:** 23 mutants, all caught. Y3, Y4, O6 and O7 needed stronger tests first, now in `int.kl`, `moves-refill.kl` and `moves-refill-ok.kl`.

