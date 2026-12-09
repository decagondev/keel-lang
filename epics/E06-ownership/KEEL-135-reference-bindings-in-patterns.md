---
title: "KEEL-135: Reference bindings in patterns"
section: tickets
summary: "Through a reference, a payload that is not Copy binds as a reference to it, not a move out: today that is O0007."
---

# KEEL-135: Reference bindings in patterns

| Field | Value |
|---|---|
| Epic | [E06: Ownership and Memory](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-072](KEEL-072-borrow-checking-with-second-class-references.md), [KEEL-132](../E08-stdlib/KEEL-132-map-with-owned-values.md) |
| Status | Todo |

## Summary

A `match` through a reference binds its payloads by value, so a payload that is not `Copy` cannot be bound at all: `match s { Full(_, v) => ... }` with `s: &Slot` holding a `Vec` is O0007 (a move out of a reference). An `Option<Vec<T>>` behind a `&` cannot be looked into, nor can any owning enum. Found in KEEL-132 (2026-11-30), which worked around it by keeping std.map's values in their own `Vec`. The self-hosted resolver (KEEL-113) will hold owning enums behind references.

Proposal: through `&x`, a binding of a payload that is not `Copy` is a `&T` to it, and through `&mut x` a `&mut T`. Today every such program is O0007, so no program that compiles changes meaning. A `Copy` payload still binds a copy.

## Manual first

keel-ownership(7) PATTERNS and BORROWS, keel-control(7) `match`, keel-errors(7) O0007.

## Subtasks

- [ ] Types: a binding's type through a reference, by `Copy`
- [ ] Ownership: the binding borrows the subject's place for as long as it is used; through `&mut`, exclusively
- [ ] VC: a reference binding reads the payload, and a write through a `&mut` one writes it
- [ ] cgen: the binding is the payload's address
- [ ] std.map: decide whether its values go back into the slots (one Vec, one lookup)
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md`

## Acceptance criteria

- `fn first(o: &Option<Vec<u8>>) -> usize` with `Some(v) => v.len()` proves and runs
- O0007 stays for a by-value move out of a reference that cannot be a borrow
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
