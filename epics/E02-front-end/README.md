---
title: "E02: Front End: Lexer and Parser"
section: epics
summary: "Turn Keel source into a faithful AST, with excellent errors and proven-by-fuzzing robustness."
---

# E02: Front End: Lexer and Parser

**Goal:** Turn Keel source into a faithful AST, with excellent errors and proven-by-fuzzing robustness.

## User stories

- **US-02.1**: As a Keel programmer, I want clear syntax errors that point at the exact token, so that I fix typos instantly.
- **US-02.2**: As an AI agent, I want a grammar with one obvious way to write each construct, so that my generated code parses first time.
- **US-02.3**: As a tool author, I want an AST that keeps comments and exact spans, so that fmt and LSP can be built on it.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-010](KEEL-010-lexer-tokens-literals-comments.md) | Lexer: tokens, literals, comments | W1 | S1.1 | KEEL-003, KEEL-004 |
| [KEEL-011](KEEL-011-newline-statement-termination.md) | Newline statement termination | W1 | S1.1 | KEEL-010 |
| [KEEL-012](KEEL-012-parser-items-params-types-contracts-blocks.md) | Parser: items, params, types, contracts, blocks | W1 | S1.1 | KEEL-010, KEEL-011 |
| [KEEL-013](KEEL-013-pratt-expressions-and-chained-comparisons.md) | Pratt expressions and chained comparisons | W1 | S1.1 | KEEL-012 |
| [KEEL-014](KEEL-014-ast-printer-and-round-trip-property.md) | AST printer and round-trip property | W1 | S1.1 | KEEL-012, KEEL-006 |
| [KEEL-015](KEEL-015-parser-error-recovery.md) | Parser error recovery | W1 | S1.2 | KEEL-012 |
| [KEEL-016](KEEL-016-syntax-loops-arrays-ranges-quantifiers.md) | Syntax: loops, arrays, ranges, quantifiers | W2 | S2.1 | KEEL-013 |
| [KEEL-019](KEEL-019-lexer-and-parser-fuzz-targets.md) | Lexer and parser fuzz targets | W2 | S2.4 | KEEL-009, KEEL-016 |
| [KEEL-126](KEEL-126-split-gt-eq-after-type-arguments.md) | Split `>=` and `>>=` after type arguments | W4 | S4.3 | KEEL-027 |
| [KEEL-017](KEEL-017-syntax-struct-enum-match-patterns-type-aliases-i.md) | Syntax: struct, enum, match, patterns, type aliases, impl | W3 | S3.1 | KEEL-016 |
| [KEEL-018](KEEL-018-syntax-spec-fn-law-lemma-ghost-reveal-by.md) | Syntax: spec fn, law, lemma, ghost, reveal, by | W3 | S3.1 | KEEL-017 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_010["KEEL-010: Lexer: tokens, literals, comments"]
    KEEL_011["KEEL-011: Newline statement termination"]
    KEEL_012["KEEL-012: Parser: items, params, types, cont"]
    KEEL_013["KEEL-013: Pratt expressions and chained comp"]
    KEEL_014["KEEL-014: AST printer and round-trip propert"]
    KEEL_015["KEEL-015: Parser error recovery"]
    KEEL_016["KEEL-016: Syntax: loops, arrays, ranges, qua"]
    KEEL_019["KEEL-019: Lexer and parser fuzz targets"]
    KEEL_126["KEEL-126: Split >= and >>= after type argumen"]
    KEEL_017["KEEL-017: Syntax: struct, enum, match, patte"]
    KEEL_018["KEEL-018: Syntax: spec fn, law, lemma, ghost"]
    KEEL_003(["KEEL-003"]) -.-> KEEL_010
    KEEL_004(["KEEL-004"]) -.-> KEEL_010
    KEEL_010 --> KEEL_011
    KEEL_010 --> KEEL_012
    KEEL_011 --> KEEL_012
    KEEL_012 --> KEEL_013
    KEEL_012 --> KEEL_014
    KEEL_006(["KEEL-006"]) -.-> KEEL_014
    KEEL_012 --> KEEL_015
    KEEL_013 --> KEEL_016
    KEEL_009(["KEEL-009"]) -.-> KEEL_019
    KEEL_016 --> KEEL_019
    KEEL_016 --> KEEL_017
    KEEL_017 --> KEEL_018
    KEEL_027(["KEEL-027"]) -.-> KEEL_126
```
