---
title: "KEEL-129: Recursive types through Box and Vec"
section: tickets
summary: "A struct or enum may contain itself through a Box or Vec: `enum Expr { Add(Box<Expr>, Box<Expr>) }` is rejected today as 'contains itself'."
---

# KEEL-129: Recursive types through Box and Vec

| Field | Value |
|---|---|
| Epic | [E03: Semantic Analysis](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.4 Retire C++ |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md) |
| Status | Todo |

## Summary

A struct or enum may contain itself through a Box or Vec: `enum Expr { Add(Box<Expr>, Box<Expr>) }` is rejected today as "contains itself". Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

## Manual first

keel-types(7): recursive types; keel-functions(7) TERMINATION: structural decreases.

## Subtasks

- [ ] Sizing: a Box or Vec is a pointer and a length, whatever it holds
- [ ] Drop order and termination of drops for recursive values
- [ ] Proofs: `decreases` over a recursive value (structural measure)
- [ ] cgen: forward declarations for recursive struct typedefs
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `enum List { Nil, Cons(u64, Box<List>) }` and a `len` with `decreases` prove and run
- The port does not wait for this: it uses index arenas (KEEL-110)
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
