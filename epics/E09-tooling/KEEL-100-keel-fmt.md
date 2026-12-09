---
title: "KEEL-100: keel fmt"
section: tickets
summary: "Canonical, option-free formatter on the AST, preserving comments."
---

# KEEL-100: keel fmt

| Field | Value |
|---|---|
| Epic | [E09 Developer Tooling](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.1 Editor experience |
| Story | US-09.1: as a Keel programmer, I want one canonical format, so that code reviews are about logic, not style |
| Depends on | [KEEL-014](../E02-front-end/KEEL-014-ast-printer-and-round-trip-property.md) |
| Status | Done |

## Summary

Canonical, option-free formatter on the AST, preserving comments.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-fmt(1)](../../manual/keel-fmt.1.md)
- [keel-style(7)](../../manual/keel-style.7.md)

## Subtasks

- [x] Manual first: keel-fmt(1) (LAYOUT rules 1 to 10 already written in KEEL-014; add comments and line breaking)
- [x] Canonical printer for W1 (done in KEEL-014: `keel::fmt::print`, law PARSE-001)
- [x] Comment attachment
- [x] Layout algorithm (100 cols)
- [x] --check mode
- [x] Format the whole repo in CI
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Repo is fmt-clean
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: fmt idempotent
- Law: parse(fmt(x)) ≅ parse(x)

## Outcome

Done 2026-11-25. **The repo is fmt-clean:** std, examples, tests/run, tests/proofs/must_pass and the 50 tested manual examples, kept so by the ctest `keel_fmt_repo_is_clean` in every preset.

- **Decided with the project lead:** comments on their own line and at a line's end, elsewhere F0001; one blank line kept where you left any; the outermost list one per line; the scope above (regress and must_fail stay as written).
- **Comment attachment:** by position. Each container (module, impl, trait, block, struct, enum, match, contracts, loop clauses) claims the comments in its gaps as it is printed (keel-fmt(1) rule 16).
- **Layout (100 cols):** a pass over the printed text, by tokens. In order: an item's head break, then the loosest logical chain after each operator, then the longest list one per line, then each piece again (rule 18).
- **--check:** lists the files that would change and exits 1. Every write is re-parsed and checked first (same tree, same comments, stable), or exit 3.
- **Laws:**
  - fmt idempotent and parse(fmt(x)) ≅ parse(x): FMT-001, with comments, and FMT-002, with line breaking, both Property;
  - PARSE-001 as before.
- **Mutation testing:** 23 mutants, all caught (one after a test was added).
- **Also:** `KEEL_IMPLEMENTED_WAVE` raised to 5, so W4 and W5 manual examples are tests now (all pass). The mutation tool reads multi-line claims.
- **Not done here:** `use` sorting (never in the manual), and breaking a line that is only an inline `if` with blocks.
