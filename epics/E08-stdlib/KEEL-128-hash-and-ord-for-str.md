---
title: "KEEL-128: Hash and Ord for str"
section: tickets
summary: "Text as keys: Hash and Eq for str, for views, and std.intern's Interner and StrMap, which own their text and are looked up by str."
---

# KEEL-128: Hash and Ord for str

| Field | Value |
|---|---|
| Epic | [E08: Standard Library](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-095](KEEL-095-std-map-verified-hashmap.md), [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md) |
| Status | Done |

## Summary

Text as keys. Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

A `str` is a reference, so no struct, `Vec` or map may hold one (keel-ownership(7) rule 4): `HashMap<str, V>` and `[str]` stored are O0005 by design, and stay so (the project lead's decision, 2026-11-29: no language change). Instead:

- `Hash` and `Eq` for `str`, for comparing and hashing views;
- std.intern(3): an `Interner` that owns its text, in one buffer, and gives each distinct text a `u32` id; and `StrMap<V>`, an interner with a value per id. Both are looked up by `str`. Sorting text sorts ids or owned buffers.

`Ord` for `str` moves to [KEEL-134](KEEL-134-laws-proven-by-lemmas.md): its transitivity law needs induction, which a law's per-impl proof cannot do today.

## Manual first

std.intern(3), new. std.map(3): `str` in the list of Hash types, and `fnv`. std.str(3): `==` on str, `impl Eq for str`. keel-proving(7) QUANTIFIERS: equal values are one value; built values inside a quantifier; BUG-0074's workaround.

## Subtasks

- [x] A hash of a str usable in specs: `fnv`, a spec fold over the bytes, and `text_hash`, a loop proven equal to it
- [x] `same` as `==` on str, proven by the identity law
- [x] `Eq` for str, in std.str (str's home module)
- [x] std.intern: `Interner` (intern, get, text, len) and `StrMap<V>` (insert, get, len), proven
- [x] The interner pattern in a must_pass test, and a run test on every compiler
- [x] `Ord` for str: moved to KEEL-134
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md`

## Acceptance criteria

- `Interner` and `StrMap<u32>` prove and run, under ASan and UBSan too
- Interning a text twice gives one id, provably (`unique`), and `get` of an absent text is `None`, provably
- `HashMap<str, u32>` stays O0005, with a test
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- `proofs/must_pass/intern.kl`: a client reasons about both types through their models
- `run/intern.kl`: 2,000 names, a word count, on every compiler, level and sanitizer
- `proofs/must_fail/equal-values-soundness.kl`: the prover change cannot prove false
- Regression tests for BUG-0075 and BUG-0076

## Outcome

Done 2026-11-29.

**std.intern.** `Interner` keeps all its text in one `StrBuf`, a span per id (where, its hash, a link), and a `HashMap<u64, u32>` from a hash to the newest id with it. Each id links to the previous id with its hash, so `get` walks one chain down, and the invariant says no id with that hash is skipped: `None` is proven to mean no id has the text. No text is there twice (`unique`). `StrMap<V>` adds a value per id. About 400 lines, no trusted code; 798 obligations in the must_pass test, stable under 3 seeds.

**The prover (vc.cpp).** Three changes, each needed and each general:

- Two `seq`s or `map`s compared with `==` are one value from there on, as structs already were (BUG-0046): `f(a) == f(b)` follows. Facts outside a seq's range or a map's keys are no longer stated, so two equal values cannot be told apart (`equal-values-soundness.kl`).
- A built value inside a quantifier (`s[i..j]`, `s.push(x)`, `s + t`) has its facts there, for every value of the binders, triggered by the term.
- A map's values have their type's range.

**Bugs.** BUG-0074 (open, S3): a contract that calls `is_ok()` gives the caller nothing until the code calls it too. BUG-0075 (S2, fixed): a match in tail position on a call that returns an owning enum used an undeclared drop flag. BUG-0076 (S2, fixed): `==` on two strs didn't compile.

**Mutations.** 22 of 24 caught: I1, I2 and I4 to I12 in std.intern and std.map, E1 (an `eq` that is always true), V1 to V3 and V5 to V7 in the prover, C1 and C2 in cgen and the runtime, D1 in drops, T1 in types. V4 and V8 are equivalent: each drops one guard (insert's values off the keys, `update`'s frame off the range), and with the other guards in place no fact pins a value there, so nothing distinguishes two equal values. V3 and V5, the guards that do matter, are caught by `equal-values-soundness.kl`. A first run's survivors were fixed: the client test now uses `Hash` on `str` and `StrMap.get`, and the `leads` lemma, which the prover already knew, was removed.
