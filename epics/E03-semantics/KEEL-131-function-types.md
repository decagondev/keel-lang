---
title: "KEEL-131: Function types"
section: tickets
summary: "`fn(A) -> B` as a type: function values, passed and called. std.sync(3) already documents one, and Z3's error handler is a C callback."
---

# KEEL-131: Function types

| Field | Value |
|---|---|
| Epic | [E03: Semantic Analysis](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.3 Self-host the back end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md) |
| Status | Todo |

## Summary

`fn(A) -> B` as a type: function values, passed and called. std.sync(3) already documents one, and Z3's error handler is a C callback. Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

## Manual first

keel-types(7) and keel-functions(7): function types.

## Subtasks

- [ ] Parse `fn(T, ...) -> R` as a type (P0002 today)
- [ ] A named function as a value; calls through a value, with the callee's contract unknown unless given
- [ ] `extern "C"` callbacks: a Keel fn exported as a C function pointer
- [ ] No closures: captured state is passed explicitly
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `fn twice(f: fn(u32) -> u32, x: u32) -> u32` checks and runs
- A C library can call back into Keel
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
