---
title: "KEEL-123: Interrupt rules"
section: tickets
summary: "with_irqs_off sections, IRQ handler effect profile."
---

# KEEL-123: Interrupt rules

| Field | Value |
|---|---|
| Epic | [E11 Concurrency, Effects and Kernel](README.md) |
| Wave | W8 Concurrency and Kernel |
| Slice | S8.3 Interrupts |
| Story | US-11.1: as an OS engineer, I want interrupt handlers that cannot block or allocate, so that a whole class of kernel bugs is a compile error |
| Depends on | [KEEL-120](KEEL-120-effect-annotations.md) |
| Status | Todo |

## Summary

with_irqs_off sections, IRQ handler effect profile.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-effects(7)](../../manual/keel-effects.7.md)

## Subtasks

- [ ] with_irqs_off
- [ ] Handler attribute
- [ ] Effect profile enforcement
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Rejected/accepted handler corpus passes
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
