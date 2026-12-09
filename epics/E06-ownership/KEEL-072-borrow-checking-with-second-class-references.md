---
title: "KEEL-072: Borrow checking with second-class references"
section: tickets
summary: "Non-lexical borrows, conflicts, and the second-class rules (no refs in fields, single-source returns)."
---

# KEEL-072: Borrow checking with second-class references

| Field | Value |
|---|---|
| Epic | [E06 Ownership and Memory](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.1 Borrow checker |
| Story | US-06.2: as a Keel programmer, I want no lifetime annotations, so that ownership stays simple |
| Depends on | [KEEL-071](KEEL-071-init-and-move-analysis.md) |
| Status | Done |

## Summary

Non-lexical borrows, conflicts, and the second-class rules (no refs in fields, single-source returns).

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-ownership(7)](../../manual/keel-ownership.7.md)

## Subtasks

- [x] Borrow liveness (backward dataflow)
- [x] Conflict detection on places
- [x] Second-class rule checks
- [x] First-source return rule (O0006)
- [x] O0002-O0006 regress tests
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- ≥ 100 ownership regress cases pass
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done. The ownership regress suite has 75 traps (O0001 to O0007) and 49 must-pass functions (`regress/own/count.ktest`: at least 100). Borrow liveness is backward dataflow over locals, with the loans each local carries. Conflicts are checked on places, with disjoint fields allowed. The second-class rules are O0005 and the first-source rule is O0006. There are no two-phase borrows: `f(&mut a, a.len)` is O0003, as keel-ownership(7) BORROWS says.
