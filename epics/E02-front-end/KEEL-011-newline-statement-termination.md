---
title: "KEEL-011: Newline statement termination"
section: tickets
summary: "Implement `nl_before` and a single shared `continues_line(prev, next, depth)` function used by parser, fmt and LSP."
---

# KEEL-011: Newline statement termination

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.1 Parse a function |
| Story | US-02.2: as an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time |
| Depends on | [KEEL-010](KEEL-010-lexer-tokens-literals-comments.md) |
| Status | Done |

## Summary

Implement `nl_before` and a single shared `continues_line(prev, next, depth)` function used by parser, fmt and LSP.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-lexical(7)](../../manual/keel-lexical.7.md)

## Subtasks

- [x] `nl_before` flag (done in KEEL-010: set by the lexer, covered by LEX-005 and `lex/newlines set nl_before`)
- [x] Bracket depth tracking
- [x] `continues_line` shared helper
- [x] Regress cases for each of the three rules
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first.** keel-lexical(7) NEWLINES was rewritten:
  - Rule 3 widened to clause keywords and `=`, after an audit of all 169 manual blocks found the rule's own example could not parse.
  - The leading-operator pitfall and the brace-after-contracts layout are documented.
  - keel-check(1) `--dump-tokens` shows `end`/`nl`.
  - keel-trusted(7)'s `...` became a comment.
- **API:** `continues_line(prev, next, innermost)`, `DelimTracker` and `statement_breaks(tokens)` in `keel/lex.h`. The third parameter is the innermost delimiter rather than a depth, so blocks inside parentheses work.
- **Every example in keel-lexical(7) NEWLINES behaves as documented.** `regress/lex/newlines-manual.ktest` extracts the example from the manual at test time and checks a reviewed golden, so the example cannot drift. `lex_manual_newlines` checks every block on every page (NL-003).
- **Regress cases for each rule:** `regress/lex/newlines.ktest`, plus 9 unit test cases.
- **Law "continues_line agrees between parser and fmt":** NL-002. Only `keel_lex` reads `nl_before`, checked by a smoke test. NL-001 checks the shared code against an independent model at 10k cases.
- **Mutations:** 14, all caught.

## Acceptance criteria

- Every example in keel-lexical(7) §Newlines behaves as documented
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: continues_line agrees between parser and fmt (shared code)
