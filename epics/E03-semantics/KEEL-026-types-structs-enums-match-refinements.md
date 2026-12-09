---
title: "KEEL-026: Types: structs, enums, match, refinements"
section: tickets
summary: "Struct/enum types, constructors, field access, exhaustiveness checking, refinement aliases."
---

# KEEL-026: Types: structs, enums, match, refinements

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.1 Data types |
| Story | US-03.1: as a Keel programmer, I want type errors that say what was expected and what was found, so that I understand mistakes immediately |
| Depends on | [KEEL-017](../E02-front-end/KEEL-017-syntax-struct-enum-match-patterns-type-aliases-i.md), [KEEL-024](KEEL-024-types-arrays-slices-ranges-for-desugaring.md) |
| Status | Done |

## Summary

Struct/enum types, constructors, field access, exhaustiveness checking, refinement aliases.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-types(7)](../../manual/keel-types.7.md)

## Subtasks

- [x] ADT definitions in TypeTable
- [x] Struct literals and field access
- [x] Match typing and exhaustiveness (T0005)
- [x] Refinement alias typing
- [x] Methods and impl resolution
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ring buffer example type-checks
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: exhaustiveness checker agrees with brute-force enumeration on small enums (property)

## Outcome

- **Manual first:** keel-types(7) (STRUCTS, ENUMS, REFINEMENT TYPES), keel-control(7) MATCH, keel-functions(7) METHODS, and keel-errors(7) T0004 to T0006 and W0004. Architecture: [05 §1, §4, §6, §7a](../../docs/architecture/05-type-checker.md).
- **ADT definitions in the TypeTable:** `Adt`, `Refined` and `Param` types, and `hir::Adt` descriptions of every struct and enum (the prelude's Option, Result and Ordering too).
- **Struct literals and field access:** each field once (T0004), through references. Assignment only in a `var` or through `&mut` (T0006, which also fixes BUG-0031).
- **Match typing and exhaustiveness (T0005):** usefulness over a pattern matrix, with W0004 for unreachable arms. Laws EXH-001 and EXH-002 (brute force on small enums, structs, bools and integer ranges) are the ticket's property.
- **Refinement aliases** check as their base. Proving them is deferred to KEEL-040 (V0011 until then, never skipped).
- **Methods and impl resolution:** `r.m()` borrows as the method asks, `Type.f()` for functions without `self`, and duplicate methods are N0002.
- **HIR nodes** for all of it, which the validator checks against the ADT descriptions.
- **Acceptance:** `examples/ring.kl` type-checks. The tests are `regress/types/data/*` (7 files), `regress/hir/datatypes.ktest`, `regress/prove/data-deferred.kl` and a new HIR unit test case. New ledger rows: EXH-001, EXH-002, DATA-001.
- **Mutations:** 32, of which 28 caught and 4 equivalent (finer integer pieces, types already stripped, a value returned after its error was reported).
- **Left for later tickets:** `?` (KEEL-090), generic types of your own (W4), and proving and emitting all of the above (KEEL-040, KEEL-057).
