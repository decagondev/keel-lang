---
title: "KEEL-120: Effect annotations"
section: tickets
summary: "effects(!block, !alloc, !panic) on fns with inference inside modules."
---

# KEEL-120: Effect annotations

| Field | Value |
|---|---|
| Epic | [E11 Concurrency, Effects and Kernel](README.md) |
| Wave | W8 Concurrency and Kernel |
| Slice | S8.1 Effects |
| Story | US-11.1: as an OS engineer, I want interrupt handlers that cannot block or allocate, so that a whole class of kernel bugs is a compile error |
| Depends on | [KEEL-087](../E07-systems/KEEL-087-keel-audit.md) |
| Status | Todo |

## Summary

effects(!block, !alloc, !panic) on fns with inference inside modules.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-effects(7)](../../manual/keel-effects.7.md)

## Subtasks

- [ ] Manual first: keel-effects(7)
- [ ] Effect syntax
- [ ] Effect inference
- [ ] Checking at call sites
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- IRQ handler calling a blocking fn is rejected
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
