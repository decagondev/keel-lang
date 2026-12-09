---
title: "KEEL-027: Generics and monomorphization"
section: tickets
summary: "Generic functions and types, checked once generically, instantiated before codegen."
---

# KEEL-027: Generics and monomorphization

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.3 Generic code |
| Story | US-03.3: as a library author, I want generics and traits with laws, so that I can write verified reusable code |
| Depends on | [KEEL-026](KEEL-026-types-structs-enums-match-refinements.md) |
| Status | Done |

## Summary

Generic functions and types, checked once generically, instantiated before codegen.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-generics(7)](../../manual/keel-generics.7.md)

## Subtasks

- [x] Manual first: keel-generics(7)
- [x] Generic params and bounds
- [x] Instantiation cache
- [x] Monomorphization pass before erase/codegen
- [x] `?` on Option and Result: typed, lowered, proven and compiled (left by KEEL-026 for KEEL-090, which did not do it; found in KEEL-070)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Generic swap, max and Option<T> work
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Notes

KEEL-090 (W3) built the start, for std only: type parameters on `impl` and `fn`, inference from the receiver and arguments, and monomorphization in lowering (architecture 05 §7c, 07 §17). This ticket opens it to user code, adds explicit type arguments, and makes reachable the uninferred-argument T0001, which KEEL-090's mutation G15 could not test.

## Outcome

Done.

- **Acceptance:** generic `swap` (with `T: Copy`), `max` (with `T: Ord`), a user `Maybe<T>` and `Pair<A, B>`, and `?` on Option and Result all check, prove and run (`run/generics.kl`, `proofs/must_pass/generics.kl`).
- **Decided 2026-11-21:**
  - `Eq`, `Ord` and `Copy` are built-in bounds until KEEL-028.
  - Type arguments are written `f::<u32>(x)`.
  - Const parameters moved to KEEL-125 (W5); until then they are P0002.
- **Design:** architecture 05 section 7d, 06 section 11, 07 section 21. Ownership is checked per instance, and errors there name the instance. `?` lowers to the `match` it means. Instantiation stops with T0001 past 32 levels or 256 parts. `keel prove` names generics no code uses.
- **Found:**
  - BUG-0039, fixed: a false proof older than W4. A value defined with machine arithmetic in one branch lent its type's range to every path.
  - BUG-0038, fixed: `{ return e }` as a `match` arm in a value was an internal error.
  - `>=` closing type arguments is not split, filed as KEEL-126.
- **Uninferred T0001** (KEEL-090's G15 could not reach it) is now tested: `let z = nothing()` in `regress/types/data/generics.kl`.
