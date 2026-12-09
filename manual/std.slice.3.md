---
title: std.slice(3)
section: manual
man: "3"
summary: Verified algorithms on slices.
---

# std.slice(3)

## NAME

std.slice: verified algorithms on slices

**Available:** W4

## SYNOPSIS

```keel
use std.slice
```

## DESCRIPTION

Searching, filling, copying, reversing and sorting slices. Everything is generic and proven for each type it is used at. The sorts are proven to leave a sorted permutation of their input: `ensures a.len == old(a.len) && sorted(a) && is_permutation(a, old(*a))`.

Order and equality are the element type's own: `cmp` of its `Ord` and `eq` of its `Eq` (std.core(3)), the functions the code calls. For the integers they are `<` and `==`. A struct sorted by one field (`impl Ord for Job` comparing `priority`) is sorted by that field, and `binary_search` finds an element that compares `Equal`. A permutation counts elements with `==`, which compares every part: a sort moves values and never changes one.

Only `swap` is trusted: it is written by the compiler, as std.vec(3)'s internals are, so that it works for any `T`, Copy or not. Every other function, both sorts included, is Keel code proven from `swap`'s contract.

## API

### `contains`

```keel
pub fn contains<T: Eq>(a: &[T], x: &T) -> bool
    ensures result == exists i in 0..a.len: a[i].eq(x)
```

### `binary_search`

```keel
pub fn binary_search<T: Ord>(a: &[T], x: &T) -> Option<usize>
    requires sorted(a)
    ensures match result {
        Some(i) => i < a.len && a[i].cmp(x) == Equal
        None => forall i in 0..a.len: a[i].cmp(x) != Equal
    }
```

O(log n). With several equal elements, any one of them.

### `fill`

```keel
pub fn fill<T: Copy>(a: &mut [T], v: T)
    ensures a.len == old(a.len) && forall i in 0..a.len: a[i] == v
```

### `copy_from`

```keel
pub fn copy_from<T: Copy>(dst: &mut [T], src: &[T])
    requires dst.len == src.len
    ensures dst.len == old(dst.len) && forall i in 0..dst.len: dst[i] == src[i]
```

### `swap`

```keel
pub trusted fn swap<T>(a: &mut [T], i: usize, j: usize)
    requires i < a.len && j < a.len
    ensures a.len == old(a.len) && a[i] == old(a[j]) && a[j] == old(a[i])
    ensures forall k in 0..a.len: k != i && k != j ==> a[k] == old(a[k])
```

Exchanges two elements; `swap(a, i, i)` changes nothing. A value moved out of `a[i]` needs one put back before the place is read (keel-ownership(7) MOVES), so Keel code cannot swap two elements that may be the same one. `swap` can.

### `reverse`

```keel
pub fn reverse<T>(a: &mut [T])
    ensures a.len == old(a.len) && forall i in 0..a.len: a[i] == old(a[a.len - 1 - i])
```

### `insertion_sort`

```keel
pub fn insertion_sort<T: Ord>(a: &mut [T])
    ensures a.len == old(a.len) && sorted(a) && is_permutation(a, old(*a))
```

O(n²) comparisons and swaps, in place. Stable: equal elements keep their order. Quick for small or nearly sorted slices.

### `sort`

```keel
pub fn sort<T: Ord>(a: &mut [T])
    ensures a.len == old(a.len) && sorted(a) && is_permutation(a, old(*a))
```

Heap sort: O(n log n) in the worst case, in place, no allocation. Not stable.

### The model

```keel
pub spec fn le<T: Ord>(x: T, y: T) -> bool                 // x.cmp(&y) != Greater
pub spec fn sorted_between<T: Ord>(a: &[T], lo: int, hi: int) -> bool
                                                            // le(a[i], a[j]) for lo <= i <= j < hi
pub spec fn sorted<T: Ord>(a: &[T]) -> bool                // le(a[i], a[j]) for i <= j
pub spec fn count<T>(a: &[T], x: T, n: int) -> nat          // how many of a[0..n] are x
pub spec fn is_permutation<T>(a: &[T], b: &[T]) -> bool    // the same elements, as many times
pub lemma perm_refl<T>(a: &[T])                            // is_permutation(a, a)
pub lemma perm_trans<T>(a: &[T], b: &[T], c: &[T])         // a ~ b and b ~ c: a ~ c
pub lemma swap_perm<T>(a: &[T], b: &[T], i: int, j: int)   // b is a with a[i], a[j] exchanged: a ~ b
```

`sorted` compares every pair, not just neighbours, so a proof uses it without induction. Like every spec function of another module, these are opaque where they are used (keel-modules(7)): `reveal slice.sorted` and `reveal slice.le` show what they say, and `reveal slice.is_permutation` and `reveal slice.count` the counts. `sorted`'s quantifier fires on `le(a[i], a[j])`: to use it, mention the comparison (`assert slice.le(a[0], a[k])`). For the integers, `le(x, y)` is then `x <= y`, since std.core's `cmp` is visible in every proof (std.core(3)), so `sorted(a)` gives `a[0] <= a[k]` too.

To keep a value of a slice in a proof, take it with `ghost let before = *a`; `ghost let before = a` borrows the slice itself, and changes with it.

## EXAMPLES

<!-- test: check W4 -->
```keel
use std.slice

fn median(a: &mut [u32]) -> u32
    requires a.len > 0
    ensures slice.sorted(a) && slice.is_permutation(a, old(*a))
{
    slice.sort(a)
    a[a.len / 2]
}
```

## SEE ALSO

[std.core(3)](std.core.3.md), [std.spec(3)](std.spec.3.md), [std.vec(3)](std.vec.3.md), [keel-ownership(7)](keel-ownership.7.md)
