---
title: "KEEL-122: SpinLock with ghost ownership tokens"
section: tickets
summary: "Locks that grant &mut access in proofs via ghost tokens."
---

# KEEL-122: SpinLock with ghost ownership tokens

| Field | Value |
|---|---|
| Epic | [E11 Concurrency, Effects and Kernel](README.md) |
| Wave | W8 Concurrency and Kernel |
| Slice | S8.2 Shared state |
| Story | US-11.2: as an OS engineer, I want locks and atomics usable in proofs, so that concurrent kernel code is verified |
| Depends on | [KEEL-121](KEEL-121-atomics.md) |
| Status | Todo |

## Summary

Locks that grant &mut access in proofs via ghost tokens.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.sync(3)](../../manual/std.sync.3.md)

## Subtasks

- [ ] Ghost token design (ADR)
- [ ] SpinLock<T>
- [ ] Lock invariant
- [ ] Example: shared counter
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Counter example proven
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
