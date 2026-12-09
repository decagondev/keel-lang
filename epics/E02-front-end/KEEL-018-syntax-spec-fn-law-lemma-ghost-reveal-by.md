---
title: "KEEL-018: Syntax: spec fn, law, lemma, ghost, reveal, by"
section: tickets
summary: "Spec-level items and ghost statements."
---

# KEEL-018: Syntax: spec fn, law, lemma, ghost, reveal, by

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.1 Data types |
| Story | US-02.2: as an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time |
| Depends on | [KEEL-017](KEEL-017-syntax-struct-enum-match-patterns-type-aliases-i.md) |
| Status | Done |

## Summary

Spec-level items and ghost statements.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-spec(7)](../../manual/keel-spec.7.md)

## Subtasks

- [x] Manual first: keel-spec(7)
- [x] spec fn, lemma, law items
- [x] `by { }` proof blocks
- [x] ghost let, reveal, lemma calls
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- All keel-spec(7) examples parse
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law PARSE-001 extended

## Outcome

- **Manual first:**
  - keel-spec(7): all six examples tagged W3 and complete.
  - keel-fmt(1) rule 15.
  - keel-lexical(7): `spec` is an item keyword.
- **spec fn, lemma, law items:** modes on functions (`spec fn`, `lemma`, `spec lemma`) and `law` items, parsed, printed, walked and generated.
- **`by { }` proof blocks:** on laws. `by` starts the line after the rule.
- **ghost let, reveal, lemma calls:** `ghost let` and `reveal f [with fuel n]` are statements. A lemma call is an ordinary call statement.
- **All keel-spec(7) examples parse,** and so does every W3 block in the manual (23). `door.kl` and `binary_search.kl` have goldens identical to their source.
- **Laws and mutations:** PARSE-001 extended; it and PARSE-002, 004 and 009 pass at 100k. 12 mutations, all caught.

