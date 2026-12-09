---
title: "KEEL-012: Parser: items, params, types, contracts, blocks"
section: tickets
summary: "Recursive-descent parser for W1 subset: fn (block and `=` bodies), params, int/bool types, requires/ensures, let/var, assign, if/else, return, calls."
---

# KEEL-012: Parser: items, params, types, contracts, blocks

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.1 Parse a function |
| Story | US-02.2: as an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time |
| Depends on | [KEEL-010](KEEL-010-lexer-tokens-literals-comments.md), [KEEL-011](KEEL-011-newline-statement-termination.md) |
| Status | Done |

## Summary

Recursive-descent parser for W1 subset: fn (block and `=` bodies), params, int/bool types, requires/ensures, let/var, assign, if/else, return, calls.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-syntax(7)](../../manual/keel-syntax.7.md)
- [keel-functions(7)](../../manual/keel-functions.7.md)

## Subtasks

- [x] Write keel-syntax(7) grammar for W1 subset
- [x] AST node definitions (arena)
- [x] parse_fn, parse_params, parse_contracts
- [x] parse_block, parse_stmt
- [x] P-codes with expected-token sets
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first:** keel-syntax(7) has a wave tag on every production and an exact W1 subset; keel-errors(7) P codes rewritten, P0006 added; keel-check(1) `--dump-ast`. keel-functions(7) already matched.
- **AST** (`keel/ast.h`): tagged structs in an arena, checked downcasts, one `walk()` for dumps and laws.
- **Parser:** `parse_fn`, `params`, `contracts`, `block`, `stmt`, plus the binary-operator layer (moved here from KEEL-013, which is re-scoped).
- **`examples/add.kl` and `examples/hello.kl` parse** with no diagnostics: `regress/parse/add.ktest` and `hello.ktest` (reviewed goldens). `add.kl` was written in this ticket.
- **Each P code has a regress test:** P0001, P0002, P0004, P0005 (exact positions), P0006 (100 000 parentheses), P0003 as XFAIL until KEEL-017 parses struct literals.
- **Law: span nesting** is PARSE-002 (Property), and **fuzz: totality** is PARSE-003, with a new `tests/fuzz/parse/` target in the nightly matrix (KEEL-019 ticked). PARSE-004 to 007 were added.
- **Mutations:** 20; 19 caught, 1 equivalent and asserted.
- **Found on the way:** BUG-0014 (spans), BUG-0015 (recovery progress), BUG-0016 (unbounded recursion: P0006), all before merge.

## Acceptance criteria

- `examples/add.kl` and `examples/hello.kl` parse
- Each P-code has a regress test
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: span nesting
- Fuzz: totality
