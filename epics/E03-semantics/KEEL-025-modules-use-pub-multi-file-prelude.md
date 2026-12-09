---
title: "KEEL-025: Modules: use, pub, multi-file, prelude"
section: tickets
summary: "Module graph, imports, visibility, cycle detection, implicit prelude."
---

# KEEL-025: Modules: use, pub, multi-file, prelude

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.3 Modules and core std |
| Story | US-03.4: as a Keel programmer, I want modules with explicit imports, so that I always know where a name comes from |
| Depends on | [KEEL-020](KEEL-020-resolver-scopes-and-defids-single-module.md), [KEEL-055](../E05-backend/KEEL-055-keel-toml-keel-new-project-discovery.md) |
| Status | Done |

## Summary

Module graph, imports, visibility, cycle detection, implicit prelude.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-modules(7)](../../manual/keel-modules.7.md)

## Subtasks

- [x] Module discovery from src/
- [x] `use a.b` and `use a.b.{x, y}`
- [x] pub visibility, N0003
- [x] Cycle detection N0004
- [x] Prelude injection
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Multi-module example builds
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: resolution independent of file discovery order

## Outcome

- **Discovery:** every `.kl` under `src/` is a module named by its path; a file whose path is not a name is a `keel:` error.
- **Imports:** `use a.b` and `use a.b.{x, y}` (the parser gained the braces). Imported names share the module's namespace (N0002 on a clash). Nothing is re-exported.
- **Visibility:** a private item, field, method or type function named from another module is N0003 at the name, with where it is defined. **Cycles:** N0004 once per cycle, at the `use` that closes it, with the whole cycle.
- **Prelude injection:** the resolver's universe (Option, Result, Ordering, min, max, the traits) is every module's prelude. std's own source modules are KEEL-090's, and until then std imports are opaque.
- **Proofs across modules:**
  - A spec fn body is hidden outside its module unless revealed.
  - A pure fn is transparent only in its own module.
  - `pub` laws of imported modules are facts.
  - Logic names are module-qualified.
  - This closes KEEL-041's opacity criterion.
- **C:** module-qualified names; the root's `main`.
- **Acceptance:** `examples/stats` (three modules) proves, builds and runs (`regress/modules/example.ktest`).
- **Law:** RES-003, "resolution does not depend on the order of the modules", on generated packages.
- **Tests:** `regress/modules/{ok,run,names,cycle,proofs,badname,example}.ktest`.
- **Mutation:** 24 mutants of the resolver, checker, prover, codegen and driver, all caught. The first run left 5 survivors, each closed with a test.
- **Found and fixed on the way:**
  - a dangling path in discovery;
  - law facts that re-proved their rule's `requires` in importers;
  - law and `forall` facts stated over constructor terms that never matched program values.

