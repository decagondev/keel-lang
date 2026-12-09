---
title: "KEEL-074: Alloc, Box, Vec"
section: tickets
summary: "Allocator capability trait, BumpAlloc, Box<T> and Vec<T> with trusted internals and value-level contracts (Vec as seq)."
---

# KEEL-074: Alloc, Box, Vec

| Field | Value |
|---|---|
| Epic | [E06 Ownership and Memory](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.2 Heap |
| Story | US-06.3: as a Keel programmer, I want heap collections with explicit allocators, so that I control memory in kernels and tools alike |
| Depends on | [KEEL-073](KEEL-073-drop-elaboration.md), [KEEL-027](../E03-semantics/KEEL-027-generics-and-monomorphization.md) |
| Status | Done |

## Summary

Allocator capability trait, BumpAlloc, Box<T> and Vec<T> with trusted internals and value-level contracts (Vec as seq).

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.alloc(3)](../../manual/std.alloc.3.md)
- [std.box(3)](../../manual/std.box.3.md)
- [std.vec(3)](../../manual/std.vec.3.md)

## Subtasks

- [x] Manual first: std.alloc(3), std.box(3), std.vec(3)
- [x] Alloc trait and BumpAlloc
- [x] Box<T>
- [x] Vec<T>: push, pop, get, len, as_slice with seq model
- [x] Audit: trusted lines ≤ 300
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Vec contracts proven against seq model
- Example using Vec runs under ASan clean
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Notes

From KEEL-071: four move mutants (M3, M12, M17, M20 in its runner) wait for a struct with a non-Copy field, which only a Box or Vec field allows (a `&mut` field is O0005). With Vec, add moves tests where:
- a struct is non-Copy because of a field (M3);
- a value is assigned to a field of a moved struct (M12);
- a Copy field of a moved struct is read (M17);
- a bool field of a moved struct is branched on (M20).
Rerun those mutants.

## Outcome

Done.

- **Acceptance:**
  - Vec's contracts are stated against its seq model, and code using Vec is proven from them (`must_pass/vec.kl`, 33 obligations; `must_fail/vec-soundness.kl`, 8 traps). The contracts themselves are assumed: the internals are trusted C, so "proven against seq" means every client is proven against the model, not that the C is.
  - A program using Vec and Box runs on every compiler and level under ASan and UBSan with leaks checked (`run/vec.kl`).
- **Decided 2026-11-21:**
  - Internals are built into the runtime: `trusted struct` and bodyless `trusted fn`s in std, whose C the compiler writes.
  - SysAlloc only in W4. BumpAlloc waits: a Vec does not borrow its allocator, so an arena over a borrowed buffer could die first.
  - Dropping frees.
  - `A: Alloc` is a generic bound.
- **Audit:** 158 trusted lines of C and 79 of contracts, 237 of 300 (`regress/cgen/trusted-budget.ktest`).
- **Left for later:** `as_mut_slice` and `Box.get_mut` (the prover does not yet follow a write through a `&mut` a call returns), `BumpAlloc`, user allocators (KEEL-080).
- **Found:** BUG-0041, fixed: a function of a generic type called through the type (`Vec.new()`) was never instantiated.
- **KEEL-071's waiting mutants** M3, M12, M17 and M20 are caught (`regress/own/moves-O0001-vec.kl`).
- **Mutation:** 28 mutants over the parser, type rules, ownership, lowering, VC, backend and drop checker, all caught. Y3 (message-only), L2 (Box equality), C8 (`Box.set` on a value that needs dropping) and O2 (did not compile) needed a second run; the tests above were extended for them.

