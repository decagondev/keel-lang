---
title: "KEEL-124: Toy microkernel"
section: tickets
summary: "Verified page allocator (no double alloc) and round-robin scheduler (fairness law), boots in QEMU."
---

# KEEL-124: Toy microkernel

| Field | Value |
|---|---|
| Epic | [E11 Concurrency, Effects and Kernel](README.md) |
| Wave | W8 Concurrency and Kernel |
| Slice | S8.4 Microkernel |
| Story | US-11.3: as an evaluator, I want a verified microkernel example, so that I can see Keel's promise delivered end to end |
| Depends on | [KEEL-122](KEEL-122-spinlock-with-ghost-ownership-tokens.md), [KEEL-123](KEEL-123-interrupt-rules.md), [KEEL-086](../E07-systems/KEEL-086-bootable-hello-kernel-in-qemu.md) |
| Status | Todo |

## Summary

Verified page allocator (no double alloc) and round-robin scheduler (fairness law), boots in QEMU.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-examples(7)](../../manual/keel-examples.7.md)

## Subtasks

- [ ] Page allocator with bitmap + laws
- [ ] Scheduler with fairness law
- [ ] Context switch (trusted asm)
- [ ] Boot + demo tasks
- [ ] Write-up in site
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Laws proven; demo boots in CI
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
