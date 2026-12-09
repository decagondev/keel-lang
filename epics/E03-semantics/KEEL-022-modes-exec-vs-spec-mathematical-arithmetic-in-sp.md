---
title: "KEEL-022: Modes: exec vs spec, mathematical arithmetic in specs"
section: tickets
summary: "Attach Mode to every expression; contracts are spec mode with math ints; T0010/T0012 enforcement."
---

# KEEL-022: Modes: exec vs spec, mathematical arithmetic in specs

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.3 Prove a contract |
| Story | US-03.2: as a Keel programmer, I want spec arithmetic to be mathematical, so that my contracts read like maths |
| Depends on | [KEEL-021](KEEL-021-type-checker-core.md) |
| Status | Done |

## Summary

Attach Mode to every expression; contracts are spec mode with math ints; T0010/T0012 enforcement.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-arith(7)](../../manual/keel-arith.7.md)
- [keel-contracts(7)](../../manual/keel-contracts.7.md)

## Subtasks

- [x] Write keel-arith(7) first
- [x] Mode inference rules
- [x] int/nat spec types
- [x] Flow restriction checks
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `requires a + b <= u32.MAX` types as math
- Using a spec value in exec code is T0010
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: HIR validator finds no exec→spec dependency

## Outcome

- **Write keel-arith(7) first:** the exact list of mathematical places, and `int`/`nat`. keel-contracts(7) MODES has the flow rules.
- **Mode inference rules:** a mode pass gives every expression its mode (context, own, children), recorded in `Typing::modes` and shown by `checkdump`.
- **int/nat spec types:** typed as mathematical integers. Arithmetic outside exec gives `int`, and integer types mix there.
- **Flow restriction checks:** T0010 (spec or ghost value in compiled code) and T0012 (spec-only type in a compiled position), each with a regress test.
- **Acceptance:** `requires a + b <= u32.MAX` types as math (`int [spec]` in the goldens), and a spec value in exec code is T0010.
- **Laws:**
  - TY-001 ("the HIR validator finds no exec→spec dependency", here on the AST until KEEL-023 builds HIR) and MODE-001 pass at 100k.
  - 11 mutations, all caught.

