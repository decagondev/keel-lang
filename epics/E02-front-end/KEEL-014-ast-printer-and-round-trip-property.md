---
title: "KEEL-014: AST printer and round-trip property"
section: tickets
summary: "A canonical AST printer (seed of `keel fmt`) and a RapidCheck AST generator."
---

# KEEL-014: AST printer and round-trip property

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.1 Parse a function |
| Story | US-02.3: as a tool author, I want an AST that keeps comments and exact spans, so that fmt and LSP can be built on it |
| Depends on | [KEEL-012](KEEL-012-parser-items-params-types-contracts-blocks.md), [KEEL-006](../E01-foundations/KEEL-006-unit-and-property-test-setup.md) |
| Status | Done |

## Summary

A canonical AST printer (seed of `keel fmt`) and a RapidCheck AST generator.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Printer for all W1 nodes
- [x] RapidCheck generator for well-formed ASTs
- [x] Round-trip property
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Printer for all W1 nodes:** `keel::fmt::print` in `keel_fmt`, following keel-fmt(1) LAYOUT (written for this ticket). Parentheses come from `ast::op_info`, now shared with the parser.
- **RapidCheck generator for well-formed ASTs:** `tests/harness/ast_gen.h`. It covers every W1 node kind, nested to depth 3 with lazy recursion.
- **Round-trip law passes 10k cases** (about 12 s), and 100k before merge. The parse fuzz target round-trips every input that parses without errors (330k runs clean).
- **Also:** unit tests per layout rule; goldens for a messy file and the three W1 examples; the LAYOUT example is checked to be canonical; a guardrail against `;` in test names.
- **Mutations:** F1 to F14, all caught. F14 turned from an equivalent mutant into a stated, tested layout rule.

## Acceptance criteria

- Round-trip law passes 10k cases
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law PARSE-001: parse(print(a)) ≅ a
