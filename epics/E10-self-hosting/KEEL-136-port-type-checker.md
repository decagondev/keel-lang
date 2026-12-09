---
title: "KEEL-136: Port the type checker"
section: tickets
summary: "Type checking, modes and exhaustiveness in Keel, diffed against the C++ checker's types, modes and diagnostics."
---

# KEEL-136: Port the type checker

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-113](KEEL-113-port-resolver.md) |
| Status | Done |

## Summary

Type checking in Keel: inference of literals and deferred variants, generics and bounds, traits, impls and laws' signatures, method calls, modes (T0010, T0012) and exhaustiveness (compiler/types without lower.cpp: about 6,500 lines of C++). Every expression's type and mode and every typed definition's type, with the checker's diagnostics, diffed against a new reference tool, `typedump`, which prints the same for the C++ checker. Types are hash-consed as in the C++ `TypeTable`; the dump prints them as text, so the two sides' numbering is free. Split from KEEL-113 on 2026-12-01; lowering to HIR split off to KEEL-138 on 2026-12-02 (project lead).

## Manual first

Internal component with no user-facing manual page. Update docs/architecture/13-bootstrap.md instead.

## Subtasks

- [x] `tests/tools/typedump.cpp`: the program as namedump loads it, each typed definition and expression (by span) with its type as text and its mode, and the checker's diagnostics
- [x] Types in Keel: the hash-consed table, substitution, refinements stripped, compatibility
- [x] Items: signatures, aliases, structs and enums, generics and bounds, traits and impls
- [x] Expressions, statements and patterns; literals and deferred variants; method calls
- [x] Modes (T0010, T0012) and exhaustiveness (W0004 and the rest)
- [x] `keelc check --std DIR FILE...`, `lexdiff.py --stage check`, `selfhost/check-diff.ktest` with mutations, a bench gate
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Identical typedump output (types, modes and diagnostics) on the corpus and on mutated files
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-12-03.

- **keelc's checker:** `keelc/src/check.kl`, `exhaust.kl` and `types.kl`, about 9,800 lines of Keel, every obligation proven (4,573 for keelc in all) and nothing trusted. `keelc check --std DIR FILE…` prints what `tests/tools/typedump.cpp` prints for the C++ checker.
- **The differential:** `selfhost/check-diff.ktest` finds 0 differences on 2,337 programs, 65 fixed inputs (lexdiff.py CHECK_EDGES, with the resolver's) and 2,000 seeded edits. About 19,000 more edits over other seeds were clean by the end. `selfhost/lex-diff-control.ktest` shows it is not vacuous.
- **Speed:** 1.04x the C++ front end, resolver and checker's time; the bench lane gates it at 2x (SELF-009).
- **Bugs found in the C++ checker by the diff, fixed in both:** BUG-0080, an impl of a trait with an error in its own declaration crashed `keel check`; BUG-0081, `map.nope` stopped it with an internal error.
- **Tests:** keelc is built once per run, by the ctest fixture `selfhost/build-keelc`, which the four diff tests share.
- **Mutations:** 13 of 13 caught (C3 and C8 after the fixed inputs they lacked; C7 by the prover).
- **Follow-up:** KEEL-139, keel's own time on large queries (13 minutes for a fully cached build of keelc). KEEL-138, lowering to HIR, is next.
