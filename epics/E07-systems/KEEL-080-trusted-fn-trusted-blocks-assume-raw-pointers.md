---
title: "KEEL-080: trusted fn, trusted blocks, assume, raw pointers"
section: tickets
summary: "The trust boundary constructs and their type rules."
---

# KEEL-080: trusted fn, trusted blocks, assume, raw pointers

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.1 Trusted boundary |
| Story | US-07.1: as an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels |
| Depends on | [KEEL-042](../E04-verification/KEEL-042-mut-in-proofs.md) |
| Status | Done |

## Summary

The trust boundary constructs and their type rules.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-trusted(7)](../../manual/keel-trusted.7.md)

## Subtasks

- [x] Manual first: keel-trusted(7)
- [x] trusted fn mode (body not verified)
- [x] trusted blocks + assume
- [x] Raw pointer types and ops (T0011 outside trusted)
- [x] VC rules: contracts assumed
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Raw pointer use outside trusted is rejected
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Notes

From KEEL-059: `--paranoid` is built and tested on unproven programs (`tests/run/paranoid.ktest`, through cgendump), since W3 has no `trusted fn`. KEEL-059's acceptance, "paranoid binaries trap on deliberately-unsound trusted code", is this ticket's to close: add a `trusted fn` whose `ensures` is false to the paranoid tests, built by `keel build --paranoid` itself.

## Outcome

Done 2026-11-22. **Raw pointer use outside trusted code is rejected:** every pointer operation and `assume` is T0011 there (`regress/types/data/trusted.kl`).

- **`trusted fn`:** its body is compiled, ownership-checked and not proven. Callers get its contract only, in code and in contracts.
- **`trusted { ... }`:** afterwards, what it wrote is unknown and its `assume`s hold. Nothing inside it is an obligation, and nothing learned inside it is kept.
- **Raw pointers:**
  - `*T` and `*mut T` are Copy, comparable and storable anywhere, and borrow nothing.
  - The minimal operation set: `*p`, `.add`, the casts, and `slice_from_raw(_mut)`.
  - In C they are `T*`.
- **What a pointer may write** (BUG-0051): exposed locals, every local whose `&mut` is taken plus every `&mut` parameter's target, are unknown after each trusted block and each call that may run trusted code, transitively. std's bodyless trusted fns are exempt.
- **Decided with the project lead:**
  - pointer types anywhere, operations trusted-only;
  - a block's writes unknown, its assumes held;
  - the minimal operation set;
  - trusted code still ownership-checked;
  - address-taken locals unknown after trusted code.
- **KEEL-059's acceptance is closed:** `run/paranoid-trusted.ktest` builds a trusted fn with a false `ensures` with `keel build --paranoid`, and it traps with exit 101.
- **Tests:**
  - `proofs/must_fail/trusted-soundness.kl` holds 14 traps.
  - `proofs/must_pass/trusted.kl`, `run/trusted.kl` (the matrix), `regress/own/trusted-ownership.kl` and `regress/types/data/trusted.kl` cover the rest.
  - Mutation testing: 21 mutants, 20 caught, G1 equivalent.
  - BUG-0052, a trusted block's tail not walked, was found by mutation.
- **Ledger:** TRUST-001 to TRUST-005; PARANOID-001 is now Tested (permanent).
- **Not done here:** extern C (KEEL-081) and inline assembly (KEEL-082), which keel-trusted(7) already describes.
