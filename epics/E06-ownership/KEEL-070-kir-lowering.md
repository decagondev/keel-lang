---
title: "KEEL-070: KIR lowering"
section: tickets
summary: "Lower HIR functions to a CFG of basic blocks and places for dataflow."
---

# KEEL-070: KIR lowering

| Field | Value |
|---|---|
| Epic | [E06 Ownership and Memory](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.1 Borrow checker |
| Story | US-06.1: as a Keel programmer, I want use-after-move and aliasing errors at compile time, so that memory bugs never reach run time |
| Depends on | [KEEL-023](../E03-semantics/KEEL-023-hir-and-hir-validator.md) |
| Status | Done |

## Summary

Lower HIR functions to a CFG of basic blocks and places for dataflow.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-ownership(7)](../../manual/keel-ownership.7.md)

## Subtasks

- [x] Manual first: keel-ownership(7)
- [x] KIR data structures
- [x] Lowering for all exec constructs
- [x] Dump `--dump-kir`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- All existing examples lower
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done. All 93 programs of the examples and corpora that check lower to KIR the validator accepts (`regress/kir/all.ktest`); `examples/uart.kl` is W5 syntax and does not check. KIR-001 holds over generated programs. `--dump-kir` prints it. A construct HIR keeps opaque (`?`, now KEEL-027's) lowers to an `Opaque` rvalue.
