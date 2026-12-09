---
title: "KEEL-017: Syntax: struct, enum, match, patterns, type aliases, impl"
section: tickets
summary: "Data type declarations, struct invariants, refinement aliases, match with patterns, impl blocks and methods."
---

# KEEL-017: Syntax: struct, enum, match, patterns, type aliases, impl

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.1 Data types |
| Story | US-02.2: as an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time |
| Depends on | [KEEL-016](KEEL-016-syntax-loops-arrays-ranges-quantifiers.md) |
| Status | Done |

## Summary

Data type declarations, struct invariants, refinement aliases, match with patterns, impl blocks and methods.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-types(7)](../../manual/keel-types.7.md)
- [keel-syntax(7)](../../manual/keel-syntax.7.md)

## Subtasks

- [x] Manual first: keel-types(7)
- [x] Struct/enum decl parsing incl. `invariant`
- [x] `type X = T where P`
- [x] Patterns and match arms
- [x] impl blocks, `self` params, method calls
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- All W3 type examples parse
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law PARSE-001 extended

## Outcome

- **Manual first:**
  - keel-types(7): examples are canonical and tagged W3 (structs, enums, refinements).
  - keel-syntax(7): type arguments are W3; a cast's type is a plain path; an impl's items are indented.
  - keel-fmt(1) LAYOUT rules 12 to 14.
  - keel-lexical(7): item lines always start a new statement, and a line break separates braced-list elements even after `>`.
- **Struct and enum declarations, including `invariant`, and `type X = T where P`:** parsed, printed, walked and generated.
- **Patterns and match arms:**
  - all seven pattern forms, guards, one arm per line
  - struct literals, with P0003 where `{` would start a block (the XFAIL is gone)
- **impl blocks, `self` params, method calls:**
  - `impl [Trait for] T`, `self`/`&self`/`&mut self`
  - method calls are field access plus call, as before
  - `test "name"` items
- **All W3 type examples parse.** `parse_manual_examples` checks 16 blocks up to W3. One tour block uses `law` and is listed as waiting for KEEL-018.
- **Laws:**
  - PARSE-001 extended to every W3 node; it and PARSE-009 pass at 100k.
  - 20 mutations, all caught; one equivalent mutant's code was removed.
  - Four bugs found before merge (BUG-0017 to BUG-0020).

