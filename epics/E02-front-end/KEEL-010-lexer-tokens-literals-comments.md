---
title: "KEEL-010: Lexer: tokens, literals, comments"
section: tickets
summary: "Hand-written lexer per architecture/02 for the full token set (later waves only add keywords)."
---

# KEEL-010: Lexer: tokens, literals, comments

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.1 Parse a function |
| Story | US-02.1: as a Keel programmer, I want clear syntax errors that point at the exact token, so that I fix typos instantly |
| Depends on | [KEEL-003](../E01-foundations/KEEL-003-support-arena-interner-span-sourcemap-result.md), [KEEL-004](../E01-foundations/KEEL-004-diag-diagnostic-diagsink-human-and-json-renderer.md) |
| Status | Done |

## Summary

Hand-written lexer per architecture/02 for the full token set (later waves only add keywords).

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-lexical(7)](../../manual/keel-lexical.7.md)

## Subtasks

- [x] Write keel-lexical(7) first
- [x] Token kinds and keyword table
- [x] Integer literals with bases, underscores, suffixes
- [x] String/byte literals and escapes
- [x] Doc comments as tokens
- [x] Error recovery L0001-L0004
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first.** keel-lexical(7) was rewritten with every rule exact. The grammar audit added `mut`, `assert` and `assume` to the reserved words and five compound assignments to the operators. keel-errors(7) and keel-check(1) (`--dump-tokens`) were updated.
- **`keel_lex`.** Covers the full token set (51 keywords, 51 punctuation kinds, plus identifiers, literals, doc comments, `_`, error and eof tokens), integer literals with bases, underscores and suffixes, string and byte literals with escapes, and doc comments as tokens. Recovery for L0001 to L0004, each with specific messages and help.
- **All lexical examples in the manual lex correctly.** More than asked: all 169 ```keel blocks on every page, in `lex_manual_examples` (LEX-007).
- **Golden regress tests for each error code.** `tests/regress/lex/L0001.kl` to `L0004.kl` check exact positions. `errors.ktest` is a human-rendering golden and `tokens.ktest` a token-dump golden.
- **Laws.**
  - LEX-001 and LEX-002 at Property, at 10k cases with an independent oracle.
  - LEX-003 (fuzz: never crashes) via a new `tests/fuzz/lex/` target: 120 s and about 296k inputs clean, replayed in every build and in the nightly matrix.
  - LEX-004 and LEX-005 at Property.
  - LEX-006, 007 and 008 as guardrails.
- **Mutations:** 18, all caught.
- **Found on the way:** BUG-0013 (operator at end of file got an out-of-bounds span), found by LEX-001 before merge.
- **Moved between tickets.** `nl_before` is done here (KEEL-011 is ticked). The lex fuzz target is done (KEEL-019 is ticked). `lexdump` is temporary, and KEEL-050 replaces it with `keel check --dump-tokens`.

## Acceptance criteria

- All lexical examples in the manual lex correctly
- Golden regress tests for each error code
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law LEX-001: tokens+trivia cover source exactly
- Law LEX-002: concat round-trip
- Fuzz: never crashes
