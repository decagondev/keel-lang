---
title: "KEEL-132: HashMap with owned values"
section: tickets
summary: "std.map with values that are not Copy (Vec, StrBuf, Box): moved in and out, lent by get, dropped with the map."
---

# KEEL-132: HashMap with owned values

| Field | Value |
|---|---|
| Epic | [E08: Standard Library](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-095](KEEL-095-std-map-verified-hashmap.md), [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md) |
| Status | Done |

## Summary

std.map needed `Copy` keys and values. Values may now own memory (`Vec`, `StrBuf`, `Box`): moved in and out, lent by `get`, dropped with the map. Keys stay `Copy`. Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

keel cannot bind an enum payload by reference (O0007 through a `&`), so a value kept inside a slot could not be lent. The project lead's decisions (2026-11-30):

- dense values in their own `Vec<V>`, with the old table as an index of positions, and one new trusted function, `Vec.replace`;
- `get` returns `Option<&V>` for every `V`;
- reference bindings in patterns as a follow-up ticket, [KEEL-135](../E06-ownership/KEEL-135-reference-bindings-in-patterns.md).

## Manual first

std.map(3): owned values, the dense layout, `get`'s loan, a run example with `Vec` values. std.vec(3): `replace`.

## Subtasks

- [x] insert moves the value in and returns the old one moved out
- [x] get returns `Option<&V>`, with the borrow tied to the map
- [x] Drops: a map drops its values; a grow moves no value; a remove moves the last value into the removed one's place
- [x] The model stays a spec map<K, V>
- [x] `Vec.replace`, trusted, within the 300-line budget
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md`

## Acceptance criteria

- `HashMap<u32, Vec<u8>>` proves and runs under ASan with no leak
- The hashmap benchmark stays within its gate
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- `proofs/must_pass/map-owned.kl`, `run/map-owned.kl`, the Vec tests for `replace`, and a regression test for BUG-0078

## Outcome

Done 2026-11-30.

**The map.** `HashMap<K: Hash + Copy, V>` is an index (`Table<K, usize>`, KEEL-095's map, private and unchanged but for `set_value` and a faster `get`) and two dense `Vec`s, keys and values. The model is a fold over positions, `pairs(keys, vals, n)`, and the invariant `indexed` says the index maps each key to its position and holds nothing else. Lemmas by induction over positions carry the model through a replaced value, an appended pair, and a remove, which moves the last pair into the removed one's place. Nothing is trusted but `Vec.replace`.

**Callers.** `get` now returns `Option<&V>`. std.intern, the map tests and the benchmark write `*v`.

**Benchmark.** A first version cost 1.16 instructions against C. Then `Table.get` returned the value from inside its probe loop, rather than `find`'s position and a second read of the slot, and that took it to 0.94, below the old 1.03. hashmap.c has the same new layout, so the comparison stays like for like.

**Proof stability.** `keeps_homed` at the `Table<u32, usize>` instance, which the old map never had, took up to 2 s or gave up depending on the solver's seed. One `assert` of the frame made it 17 ms on every seed.

**Mutations.** 14 of 14 caught: M1 to M12 in std.map (the loan, the replace, the new key's position, each undo, each step of a remove, the index's lookup, the counting lemma, the invariant's second half), R1 in Vec.replace's C, T1 in the bound check.

**Bugs.** BUG-0078 (S2, fixed): a bounded struct's or enum's field of another bounded generic type was refused, its own bounds not in scope.
