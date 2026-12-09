---
title: "KEEL-092: std.slice verified algorithms"
section: tickets
summary: "binary_search, contains, fill, copy_from, reverse, insertion and heap sort proven sorted + permutation."
---

# KEEL-092: std.slice verified algorithms

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.4 Verified std algorithms |
| Story | US-08.2: as a Keel programmer, I want verified collections and algorithms, so that my code inherits their guarantees |
| Depends on | [KEEL-091](KEEL-091-std-num-and-std-mem.md), [KEEL-096](KEEL-096-std-spec-seq-set-map-lemma-library.md), [KEEL-028](../E03-semantics/KEEL-028-traits-with-laws.md) |
| Status | Done |

## Summary

binary_search, contains, fill, copy_from, reverse, insertion and heap sort proven sorted + permutation.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.slice(3)](../../manual/std.slice.3.md)

## Subtasks

- [x] Manual first
- [x] Implementations
- [x] Sortedness and permutation proofs
- [x] Benchmarks: deferred to KEEL-061, as decided
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- sort proven: sorted(result) && perm(result, old)
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-22. **sort proven: `sorted(result) && perm(result, old)`.** Both sorts ensure `a.len == old(a.len) && sorted(a) && is_permutation(a, old(*a))` for any `T: Ord`.

- **std.slice** (std.slice(3)): `contains`, `binary_search`, `fill`, `copy_from`, `swap`, `reverse`, `insertion_sort` (stable) and `sort` (heap sort, O(n log n), in place).
  - Everything is generic and proven per instance.
  - `swap` is the one trusted function, written by the compiler, so that values with a Drop sort too.
  - `must_pass/slice.kl` and `slice-structs.kl` prove 711 obligations at four element types; `must_fail/slice-soundness.kl` holds 9 traps; `run/slice.kl` runs on the whole matrix, with each Drop value dropped exactly once.
- **Decided with the project lead:**
  - `T: Ord` with a new law, `transitive_le`;
  - both sorts;
  - benchmarks in KEEL-061, whose sort subtask now names these;
  - contracts in the type's own `eq` and `cmp`;
  - a built-in `swap`.
- **Compiler changes it needed** (architecture 07 section 25, 08 section 15, 05 section 7h, 09 section 16):
  - std.core visible in every module;
  - laws stated as values;
  - definitions and pure calls inside quantifiers;
  - per-pair struct equality;
  - `match` joins that keep what arms learned;
  - the trigger fallback;
  - `reveal` reaching generic instances;
  - quantifier weight 1 in the solver;
  - arrays for generic slice parameters.
- **Bugs found and fixed:** BUG-0045 to BUG-0050.
- **Ledger:** SLICE-001, SLICE-002, VC-006 and SMT-004.
- **Mutation testing:** 17 mutants. 15 are caught. L1 is equivalent: Q2's rule already makes a pure call in a law's quantifier a value. T1 showed that triggering laws only by all their terms was needed only while BUG-0049 stood, so that change was dropped.
