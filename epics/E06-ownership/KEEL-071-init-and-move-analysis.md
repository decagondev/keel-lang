---
title: "KEEL-071: Init and move analysis"
section: tickets
summary: "Forward dataflow for initialized/moved state; O0001 use after move."
---

# KEEL-071: Init and move analysis

| Field | Value |
|---|---|
| Epic | [E06 Ownership and Memory](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.1 Borrow checker |
| Story | US-06.1: as a Keel programmer, I want use-after-move and aliasing errors at compile time, so that memory bugs never reach run time |
| Depends on | [KEEL-070](KEEL-070-kir-lowering.md) |
| Status | Done |

## Summary

Forward dataflow for initialized/moved state; O0001 use after move.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Copy trait detection
- [x] Move semantics for non-Copy
- [x] Forward dataflow
- [x] O0001 diagnostics with move site label
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ownership regress cases pass
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done, with Copy structural (the project lead's decision; keel-types(7) COPY AND MOVE).

- **Copy detection:** `own::is_copy`.
- **Moves:** assignments, aggregates and call arguments move a non-Copy value; a direct `&mut` argument is lent again.
- **Dataflow:** forward, to a fixpoint, over move paths cut at a deref or an index.
- **Diagnostics:** O0001 with the move site as a second label; O0007 for a move out of a reference or an element.
- **Tests:** the move cases in `regress/own/` (10 O0001 traps, 3 O0007, and a file of what must pass) count toward the W4 gate's 100 ownership cases.
- **Out of scope:** field-level partial moves are implemented, but cannot be tested until a struct may hold a non-Copy field, which needs Box or Vec (KEEL-074). Their tests come with it.
- **Found on the way:** BUG-0034.
