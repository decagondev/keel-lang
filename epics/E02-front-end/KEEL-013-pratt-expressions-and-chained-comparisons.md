---
title: "KEEL-013: Pratt expressions and chained comparisons"
section: tickets
summary: "Prefix and postfix operators, casts and indexing on top of the binary layer from KEEL-012."
---

# KEEL-013: Pratt expressions and chained comparisons

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.1 Parse a function |
| Story | US-02.2: as an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time |
| Depends on | [KEEL-012](KEEL-012-parser-items-params-types-contracts-blocks.md) |
| Status | Done |

## Summary

Prefix operators (`- ! * & &mut`), `as`, indexing and slicing (`a[i]`, `a[i..j]`) and `?`, on top of the binary-operator layer (the precedence table, chains and P0005), which KEEL-012 implemented because `examples/add.kl` needs it.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-syntax(7)](../../manual/keel-syntax.7.md)

## Subtasks

- [x] Precedence table as data (done in KEEL-012)
- [x] Infix handler (done in KEEL-012)
- [x] Prefix handler: `- ! * & &mut`
- [x] Postfix: `[i]`, `[i..j]`, `?`; and `as` at level 13
- [x] Chain node for comparisons (done in KEEL-012)
- [x] `==>`/`<==>` parsed always, P0005 for unparenthesized mixes (done in KEEL-012); the spec-only check is the type checker's
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first:** keel-syntax(7) grammar for `postfix`, `prefix` and `cast` (repeatable `as`), plus an examples table of non-obvious groupings.
- **Prefix handler** `- ! * & &mut`, right-associative, with the depth guard. **Postfix** `[i]`, `[i..j]` (an index by a range) and `?`. **`as`** at level 13, left-associative.
- **`examples/basics.kl` parses with no diagnostics:** `regress/parse/basics.ktest`, a reviewed golden of every contract's grouping.
- **Precedence golden tests for every level pair:** `regress/parse/precedence.ktest` (213 expressions), each line also checked against the independent model.
- **Law "print(parse(e)) fully parenthesized equals the expected tree":** PARSE-008, at Property, against a shunting-yard model of the manual's table.
- **Mutations:** Q1 to Q8, all caught. P1 to P21 from KEEL-012 were re-run on the final code.

## Acceptance criteria

- `examples/basics.kl` parses with no diagnostics (today its only errors are prefix `-` and `as`)

- Precedence golden tests for every level pair
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: print(parse(e)) fully-parenthesized equals expected tree
