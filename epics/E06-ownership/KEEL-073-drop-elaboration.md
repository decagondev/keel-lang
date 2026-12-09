---
title: "KEEL-073: Drop elaboration"
section: tickets
summary: "Insert drops at scope ends, drop flags for conditional moves, Drop trait."
---

# KEEL-073: Drop elaboration

| Field | Value |
|---|---|
| Epic | [E06 Ownership and Memory](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.2 Heap |
| Story | US-06.3: as a Keel programmer, I want heap collections with explicit allocators, so that I control memory in kernels and tools alike |
| Depends on | [KEEL-072](KEEL-072-borrow-checking-with-second-class-references.md) |
| Status | Done |

## Summary

Insert drops at scope ends, drop flags for conditional moves, Drop trait.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Drop trait
- [x] Drop insertion
- [x] Drop flags
- [x] Regress: drop order
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Drop-exactly-once property holds
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: each owned value dropped or moved exactly once on every path

## Outcome

Done.

- **Acceptance:** the drop-exactly-once property holds. Law DROP-001 checks generated programs heavy on moves, flags, temporaries and match arms against an independent drop checker on KIR (60,000 clean, 83% of them accepted by the ownership pass). Four run programs print each drop, in order, on every compiler and level and under ASan and UBSan: `run/drops.kl`, `drops-more.kl`, `drops-places.kl`, `drops-flags.kl`.
- **Decided 2026-11-21:**
  - Drops are decided in exec HIR, after erasure, and checked on KIR.
  - Part moves follow Rust's rules, and moving out of a type with its own `drop` is O0007.
  - `x.drop()` is T0001; `std.mem.drop` comes with KEEL-091.
- **Design:** keel-ownership(7) DROP; architecture 06 section 12, 09 section 13. Types with a Drop are not Copy. Flags are kept field by field. A match arm that takes a part takes the whole subject, and the parts it ignores are dropped at the arm's end. That is the one difference from Rust, in order only.
- **Found on the way** (in this ticket's own code, before it landed):
  - `&mut x` read as a move;
  - two Maybe fields merged under one flag;
  - a whole-struct flag gone stale when a field moved.
  The checker found all three.
- **Mutation:** 36 mutants over the elaborator, the backend, the type rules, the move checker and lowering. 34 are caught; D10 and D18 are equivalent. D16 (no loop fixpoint), D18 and D19 survived the first run, and T4 survived as message-only; `run/drops-flags.kl` and `drop-messages.ktest` were added for them.

