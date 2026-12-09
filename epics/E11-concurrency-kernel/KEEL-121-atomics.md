---
title: "KEEL-121: Atomics"
section: tickets
summary: "Atomic<T> with a documented subset of the C11 memory model, trusted core, contracts."
---

# KEEL-121: Atomics

| Field | Value |
|---|---|
| Epic | [E11 Concurrency, Effects and Kernel](README.md) |
| Wave | W8 Concurrency and Kernel |
| Slice | S8.2 Shared state |
| Story | US-11.2: as an OS engineer, I want locks and atomics usable in proofs, so that concurrent kernel code is verified |
| Depends on | [KEEL-120](KEEL-120-effect-annotations.md) |
| Status | Todo |

## Summary

Atomic<T> with a documented subset of the C11 memory model, trusted core, contracts.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.sync(3)](../../manual/std.sync.3.md)

## Subtasks

- [ ] Manual first
- [ ] Atomic load/store/cas
- [ ] Contracts
- [ ] Litmus tests
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Litmus tests pass on x86_64 and riscv64 QEMU
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
