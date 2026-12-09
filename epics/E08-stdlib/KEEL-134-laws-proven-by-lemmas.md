---
title: "KEEL-134: Laws proven by lemmas, and Ord for str"
section: tickets
summary: "Let an impl prove a law that needs induction with a lemma of its own, and use it to give str a byte-wise Ord with its laws."
---

# KEEL-134: Laws proven by lemmas, and Ord for str

| Field | Value |
|---|---|
| Epic | [E08: Standard Library](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-128](KEEL-128-hash-and-ord-for-str.md) |
| Status | Todo |

## Summary

A trait's laws are proven for each impl automatically, with the law's own `by` block, which is generic. `Ord`'s transitivity for `str` (byte-wise, shorter first on a tie) needs induction over the common prefix, which no generic block can give. Let an impl name a lemma that proves a law for it, and use that to give `str` its `Ord`. Split from KEEL-128 (2026-11-29).

## Manual first

keel-generics(7) LAWS: a law proven by the impl's lemma. std.str(3) and std.core(3): `Ord` for `str`.

## Subtasks

- [ ] Syntax and checking: an impl's `law name by lemma(...)`, the lemma's ensures the law at the impl's type
- [ ] `impl Ord for str`, byte-wise, with `compare` and its spec `lex`
- [ ] Reflexive, antisymmetric, transitive and consistent laws proven for it
- [ ] `std.slice.sort` on a `[StrBuf]`, or on ids by their text
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md`

## Acceptance criteria

- `impl Ord for str` proves all four laws
- Sorting interned names by text proves and runs
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
