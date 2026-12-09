---
title: std.spec(3)
section: manual
man: "3"
summary: Mathematical sequences, sets, maps and lemmas for proofs.
---

# std.spec(3)

## NAME

std.spec: mathematical sequences, sets, maps and lemmas for proofs

**Available:** W3

## SYNOPSIS

```keel
use std.spec.{sorted, sum, count, is_permutation, sorted_sub, sum_split, perm_trans}
```

## DESCRIPTION

Ghost-only. Nothing here is compiled. The types `seq<T>`, `set<T>` and `map<K, V>` (and `int`, `nat`) are built in and need no `use`: they can appear in any contract, spec function, law, lemma or ghost code, and nowhere else (`T0012`). `use std.spec` brings in the spec functions and lemmas below, which are written in Keel and proven like any other module (`std/spec.kl`).

A `seq`, `set` or `map` is a value: two are `==` when they have the same elements (and, for a map, the same keys with the same values), however they were built.

## API

### `seq<T>`

A finite sequence, indexed from 0.

| Operation | Type | Meaning |
|---|---|---|
| `s.len` | `int` | its length, `>= 0` |
| `s[i]` | `T` | element `i`; for `i` outside `0..s.len`, some value nothing is known about |
| `s[a..b]` | `seq<T>` | elements `a` to `b - 1`, for `0 <= a <= b <= s.len` |
| `s + t` | `seq<T>` | `s` then `t` |
| `s.update(i, v)` | `seq<T>` | `s` with element `i` replaced by `v` (`0 <= i < s.len`) |
| `s.push(v)` | `seq<T>` | `s` then `v` |
| `seq.empty()` | `seq<T>` | no elements (`T` from the expected type) |
| `seq.of(a)` | `seq<T>` | the elements of an array or slice `a` of `T` |

### `set<T>`

| Operation | Type | Meaning |
|---|---|---|
| `s.contains(x)` | `bool` | `x` is in `s` |
| `s.insert(x)` | `set<T>` | `s` and `x` |
| `s.remove(x)` | `set<T>` | `s` without `x` |
| `s.len` | `int` | how many elements, `>= 0` |
| `s.subset(t)` | `bool` | every element of `s` is in `t` |
| `set.empty()` | `set<T>` | no elements |

### `map<K, V>`

| Operation | Type | Meaning |
|---|---|---|
| `m.contains(k)` | `bool` | `k` is a key of `m` |
| `m[k]` | `V` | the value at key `k`; for a key not in `m`, some value nothing is known about |
| `m.insert(k, v)` | `map<K, V>` | `m` with `k` mapped to `v` |
| `m.remove(k)` | `map<K, V>` | `m` without key `k` |
| `m.keys()` | `set<K>` | the keys |
| `m.len` | `int` | how many keys, `>= 0`: one more after inserting a new key, one fewer after removing one that was there (KEEL-095) |
| `map.empty()` | `map<K, V>` | no keys |

### Spec functions

```keel
pub spec fn sorted(a: seq<int>) -> bool             // every element is <= every later one
pub spec fn sum(a: seq<int>, lo: int, hi: int) -> int   // a[lo] + ... + a[hi - 1]
pub spec fn count(a: seq<int>, x: int, n: int) -> nat   // how many of a[0..n] are x
pub spec fn is_permutation(a: seq<int>, b: seq<int>) -> bool  // same elements, as many times
```

`sum` and `count` take index bounds rather than slices: a recursive spec fn that slices its argument makes a new sequence at every level, which the prover cannot relate to the sequence it started from without induction.

### `sorted_sub`

```keel
pub lemma sorted_sub(a: seq<int>, i: int, j: int)
    requires sorted(a) && 0 <= i <= j <= a.len
    ensures sorted(a[i..j])
```

### `perm_trans`

```keel
pub lemma perm_trans(a: seq<int>, b: seq<int>, c: seq<int>)
    requires is_permutation(a, b) && is_permutation(b, c)
    ensures is_permutation(a, c)
```

These lemmas are over `seq<int>`. Generic code (keel-generics(7)) lets you write a `perm_trans<T>` of your own; std's lemmas are not generic yet.

### `sum_split`

```keel
pub lemma sum_split(a: seq<int>, lo: int, k: int, hi: int)
    requires lo <= k <= hi
    ensures sum(a, lo, hi) == sum(a, lo, k) + sum(a, k, hi)
```

## EXAMPLE

<!-- test: check W3 -->
```keel
use std.spec.{sum, sum_split}

fn halves(a: &[u8]) -> u64
    requires a.len <= 1000
{
    ghost let s = seq.of(a)
    sum_split(s, 0, a.len / 2, a.len)
    0
}
```

## SEE ALSO

[keel-spec(7)](keel-spec.7.md), [keel-types(7)](keel-types.7.md) SPEC-ONLY TYPES
