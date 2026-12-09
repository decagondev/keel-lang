---
title: "KEEL-021: Type checker core"
section: tickets
summary: "Bidirectional checking for ints, bool, unit, never, functions, let/var, if, return, calls; literal typing; `as` casts."
---

# KEEL-021: Type checker core

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.2 Type a function |
| Story | US-03.1: as a Keel programmer, I want type errors that say what was expected and what was found, so that I understand mistakes immediately |
| Depends on | [KEEL-020](KEEL-020-resolver-scopes-and-defids-single-module.md) |
| Status | Done |

## Summary

Bidirectional checking for ints, bool, unit, never, functions, let/var, if, return, calls; literal typing; `as` casts.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-types(7)](../../manual/keel-types.7.md)

## Subtasks

- [x] TypeTable with hash-consing
- [x] check/infer for W1 expressions
- [x] Literal defaulting
- [x] Mutability: assignment to `let` is T0006
- [x] T-codes with expected/found
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- add.kl and hello.kl type-check
- Each T-code has a regress test
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:**
  - keel-types(7) TYPE CHECKING, with the operator table, flexible literals and mathematical integers in contracts
  - keel-errors(7) T codes
- **TypeTable with hash-consing:** `keel/types.h`. TypeId equality is type equality (unit-tested, mutation M15).
- **check/infer for W1 expressions:** literals, names, unary and binary operators, chains, casts, calls, `if`, blocks, `let`/`var`, assignment, `return`, `assert`, contracts, `T.MIN`/`T.MAX`. Later-wave constructs are Opaque but still walked.
- **Literal defaulting:** a literal takes the expected type, else `i32`. Anything made only of literals takes the other side's type, and a literal must fit its type.
- **Mutability:** assigning to a `let` or a parameter is T0006. The resolver records `var` as `is_mut`.
- **T-codes with expected/found:** T0001, T0002, T0003, T0004 (integer members) and T0006, each with a regress test.
- **add.kl and hello.kl type-check,** with type goldens, and so does every example.
- **Laws and mutations:**
  - TC-001 and TC-002 pass at 100k.
  - 20 mutations: 19 caught, one equivalent removed.
  - Two bugs found before merge (BUG-0022, BUG-0023).

