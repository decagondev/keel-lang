---
title: "KEEL-015: Parser error recovery"
section: tickets
summary: "Sync points and Error nodes so one mistake yields one diagnostic."
---

# KEEL-015: Parser error recovery

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.2 Type a function |
| Story | US-02.1: as a Keel programmer, I want clear syntax errors that point at the exact token, so that I fix typos instantly |
| Depends on | [KEEL-012](KEEL-012-parser-items-params-types-contracts-blocks.md) |
| Status | Done |

## Summary

Sync points and Error nodes so one mistake yields one diagnostic.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Sync at newline / item keyword / closing bracket (a first version is in KEEL-012: one diagnostic per token position, statement/item/list sync, progress asserted; this ticket proves it on 30 typos)
- [x] Error node kinds
- [x] Later stages skip Error subtrees
- [x] Regress: 30 typo cases each producing exactly one diagnostic
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Sync points:** the end of a statement, a line starting with an item keyword (also reset in `lex::statement_breaks`), and the next `,` or closer in a list. Quiet mode after an error until the next statement, item or comma.
- **Error node kinds** (Expr, Stmt, Type, Item) exist since KEEL-012. **Later stages skip Error subtrees** through `ast::has_errors(item)`.
- **No cascading errors in the typo corpus:** 30 cases in `tests/regress/parse/typos/`, each exactly one diagnostic at a computed position, with did-you-mean hints where a keyword is misspelled.
- **Law PARSE-009 (locality)** at Property, 100k before merge.
- **Mutations:** 12; 11 caught, 1 equivalent (the dead code it exposed was removed).

## Acceptance criteria

- No cascading errors in the typo corpus
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
