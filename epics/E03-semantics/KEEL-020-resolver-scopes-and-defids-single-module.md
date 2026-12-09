---
title: "KEEL-020: Resolver: scopes and DefIds (single module)"
section: tickets
summary: "Name resolution for one module: declare items, bind locals/params, `result`/`old` validity."
---

# KEEL-020: Resolver: scopes and DefIds (single module)

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.2 Type a function |
| Story | US-03.1: as a Keel programmer, I want type errors that say what was expected and what was found, so that I understand mistakes immediately |
| Depends on | [KEEL-012](../E02-front-end/KEEL-012-parser-items-params-types-contracts-blocks.md) |
| Status | Done |

## Summary

Name resolution for one module: declare items, bind locals/params, `result`/`old` validity.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-modules(7)](../../manual/keel-modules.7.md)

## Subtasks

- [x] DefTable, DefId
- [x] Two-pass declare/resolve
- [x] Scope stack
- [x] N0001 with edit-distance suggestions
- [x] N0005/N0006
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Regress tests for each N-code
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: resolution independent of item order

## Outcome

- **Manual first:**
  - keel-modules(7) NAMES IN A MODULE and an exact PRELUDE
  - keel-errors(7) N codes, with N0007 new
  - std.spec(3): spec types are built in
- **DefTable, DefId:** in `keel/resolve.h`, with node→use and node→declaration maps. `%{resolvedump}` prints them.
- **Two-pass declare/resolve:** items in any order. A name defined twice is ambiguous rather than first-wins (BUG-0021).
- **Scope stack:**
  - blocks, parameters, module, then prelude and built-ins
  - special scopes for invariants (fields, `self`), aliases' `where`, methods' `self`, and `expect` in tests
  - bare variants deferred to the type checker
- **N0001 with edit-distance suggestions:** one edit for names of up to four characters, two for longer ones, none on a tie.
- **N0005/N0006:** `old` in `ensures` and loop invariants only; `result` in `ensures` only. N0007 and W0003 too.
- **Regress tests for each N code:** N0001 (two), N0002, N0005, N0006, N0007 and W0003, plus use goldens for `door.kl` and `ring.kl`. N0003 and N0004 need several modules and arrive with KEEL-025.
- **Laws:** RES-001 (order independence, strict) and RES-002 (every name resolved, declared, deferred or reported) pass at 100k. 23 mutations, all caught.

