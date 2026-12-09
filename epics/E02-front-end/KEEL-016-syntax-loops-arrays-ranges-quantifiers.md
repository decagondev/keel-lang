---
title: "KEEL-016: Syntax: loops, arrays, ranges, quantifiers"
section: tickets
summary: "while/for with invariant/decreases, break/continue, arrays, slices, indexing, ranges, forall/exists, old, result, assert."
---

# KEEL-016: Syntax: loops, arrays, ranges, quantifiers

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.1 Loops and arrays compile |
| Story | US-02.2: as an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time |
| Depends on | [KEEL-013](KEEL-013-pratt-expressions-and-chained-comparisons.md) |
| Status | Done |

## Summary

while/for with invariant/decreases, break/continue, arrays, slices, indexing, ranges, forall/exists, old, result, assert.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-control(7)](../../manual/keel-control.7.md)
- [keel-contracts(7)](../../manual/keel-contracts.7.md)

## Subtasks

- [x] Update keel-syntax(7) and keel-control(7) first
- [x] Loop contract clauses
- [x] Array/slice type syntax and literals
- [x] Quantifier expressions
- [x] AST printer + generator updates
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first:** keel-syntax(7), keel-control(7) (a real `while` example tagged W2) and keel-fmt(1) LAYOUT (rule 5, plus range spacing and one-statement bodies). keel-contracts(7) already matched the syntax.
- **Loop contract clauses, array/slice type syntax and literals, and quantifier expressions:** parsed, printed, walked and generated. `const` items, `old(e)` and `@trigger` are in too.
- **AST printer + generator updates:** every W2 node. PARSE-001 extended (100k clean).
- **All W2 manual examples parse:** `parse_manual_examples` now checks W1 and W2 tags (12 blocks). `sum.kl` and `max_of.kl` have reviewed goldens identical to their source.

## Acceptance criteria

- All W2 manual examples parse
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law PARSE-001 extended to new nodes
