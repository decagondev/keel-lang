---
title: "KEEL-083: Layout attributes"
section: tickets
summary: "@repr(C), @packed, @align(N), @section, @naked, @export with static layout checks."
---

# KEEL-083: Layout attributes

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.2 Hardware control |
| Story | US-07.1: as an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels |
| Depends on | [KEEL-057](../E05-backend/KEEL-057-c-backend-structs-enums-match.md) |
| Status | Done |

## Summary

@repr(C), @packed, @align(N), @section, @naked, @export with static layout checks.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-layout(7)](../../manual/keel-layout.7.md)

## Subtasks

- [x] Manual first: keel-layout(7)
- [x] Attribute parsing and validation
- [x] Layout computation
- [x] Static assertions: `const _ = assert(size_of<T>() == 8)`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Layout matches C for all @repr(C) tests
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: Keel size/align equals C's for repr(C) structs (differential)

## Outcome

Done 2026-11-24. **Layout matches C for every @repr(C) test.** Each @repr(C) typedef in the emitted C carries a `_Static_assert` of Keel's size and alignment, and all of them are emitted, so every build checks Keel against the C compiler. The law LAYOUT-001 (`regress/cgen/layout-law.ktest`) adds 600 random packed, aligned and nested types under gcc and clang.

- **`@repr(C)` structs and fieldless enums:**
  - Their fields are C-layout types.
  - They cross the C ABI by value and by pointer. libc `div` returns a `div_t` (`run/layout.kl`).
- **`@packed` and `@align(N)`:**
  - A reference to a packed field is refused.
  - A packed struct holding an `@align` type is refused: gcc warns on it under `-Werror`, clang does not, and the random law found it.
- **`@section(".name")` and `@naked`:**
  - Placed consts are `used` static objects: the Multiboot header's 12 bytes at alignment 4 (`run/layout-freestanding.ktest`).
  - Naked trusted fns compile to their asm alone.
- **`size_of::<T>()` and `align_of::<T>()`** for C-layout types, and `const _ = assert(cond)` checked at compile time (T0013).
- **Decided with the project lead:**
  - `const _ = assert(size_of::<T>() == 8)` with `::<T>`;
  - `size_of` of C-layout types only;
  - fieldless 4-byte @repr(C) enums;
  - @repr(C) structs by value and by pointer across the ABI.
- **Tests:**
  - `run/layout.kl` (the matrix), `run/layout-freestanding.ktest`, `regress/cgen/layout-law.ktest` and the golden `regress/cgen/layout.ktest`;
  - `regress/types/data/layout.kl` (29 refusals), `layout-assert.kl`, `layout-messages.ktest` and `regress/parse/const-assert.kl`;
  - `proofs/must_pass/layout.kl` and `proofs/must_fail/layout-soundness.kl`;
  - a fmt unit test.
  - Mutation testing: 41 mutants, all caught.
- **Ledger:** LAYOUT-001 to LAYOUT-004.
- **Not done here:**
  - `@export` on consts, `@copy`, `@inline`/`@noinline`, `@panic_handler` (KEEL-084), `@may_diverge`, `@bitvector` (KEEL-088) and `@timeout`;
  - tagged-union @repr(C) enums.
