---
title: "KEEL-095: std.map: verified HashMap"
section: tickets
summary: "Open-addressing HashMap<K,V> modelled as map<K,V>."
---

# KEEL-095: std.map: verified HashMap

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.2 Std for real programs |
| Story | US-08.2: as a Keel programmer, I want verified collections and algorithms, so that my code inherits their guarantees |
| Depends on | [KEEL-074](../E06-ownership/KEEL-074-alloc-box-vec.md) |
| Status | Done |

## Summary

Open-addressing HashMap<K,V> modelled as map<K,V>.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.map(3)](../../manual/std.map.3.md)

## Subtasks

- [x] Manual first
- [x] Hash trait
- [x] Open addressing with tombstones
- [x] Contracts against map<K,V> model
- [x] Benchmarks
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- get/insert/remove contracts proven
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done on 2026-11-26. The project lead's decisions:
- key equality is `==`, by the `Hash` trait's law;
- the table grows;
- `m.len` is added to std.spec;
- the slots are a `Vec` and are proven;
- keys and values are `Copy` for now;
- structs may have bounds.

**What was built:**
- **std/map.kl is proven Keel,** about 600 lines with nothing trusted. `HashMap<K: Hash, V>` has `new`, `len`, `contains`, `get`, `insert` and `remove`, each with an exact contract on `view()`, a spec `map<K, V>`. It uses open addressing, linear probing, tombstones, growth to twice the size, and slots that record their key's home. The invariant is no duplicates, probe paths without empty slots, correct homes, and a key count below the slot count. About twenty sequence lemmas carry it, and it proves at about 250 obligations per instance, stable under 8 seeds.
- **The `Hash` trait,** whose law makes `same` be `==`, with impls for every integer type and `bool`.
- **Bounds on a struct's or enum's type parameters.** Types written, literals and constructors are checked in the bounds of the generic they appear in (T0001), and the struct's invariant may call the bounds' methods.
- **`m.len` for spec maps,** and `num.rem`.
- **The hashmap benchmark** now runs std.map against the same algorithm in C, at a ratio of 0.96.
- **Recorded:** BUG-0062 (Z3 gives up through keel's API where the binary proves the same text) and BUG-0063 (a struct's invariant is not known for a payload or across a loop), both open, each with its mitigation in std.map.
- **Tests:**
  - `proofs/must_pass/map.kl`, at four instances including a key type of the client's own;
  - `proofs/must_fail/map-wrong-value.kl` and `map-hash-law.kl`;
  - `run/map.kl`, on every compiler, level and sanitizer: growth to 1,000 keys, tombstones, reinsertion and signed, `u8` and `bool` keys;
  - `regress/types/T0001-struct-bound.kl`;
  - `proofs/must_pass/struct-bound.kl` and `proofs/must_fail/V0012-struct-bound.kl`;
  - `map.len` cases in `collections.kl` and `collections-soundness.kl`;
  - `proofs/cache-map.ktest`, `determinism-map.ktest` and `smt-replay/map.ktest`.
- **Mutation:** 28 mutants, all caught. They cover struct bounds in the type checker and the lowering of a bound's call, the verifier's map key counts, std.map itself (search, step, home, counting, tombstones, growth, the `Hash` law, the triggers, `%` in plain sight) and `num.rem`.
