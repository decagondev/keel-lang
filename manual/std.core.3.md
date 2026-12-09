---
title: std.core(3)
section: manual
man: "3"
summary: Primitive constants, Ordering and the core traits.
---

# std.core(3)

## NAME

std.core: primitive constants, Ordering and the core traits

**Available:** W3 (constants W1); `Eq`, `Ord`, `Copy` and `Drop` W4 (keel-generics(7), KEEL-028). `Hash` and `Default` come with the collections that need them. `min` and `max` are built in for integers.

## SYNOPSIS

```keel
// std.core is in the prelude
```

## DESCRIPTION

Always in scope. Defines integer limits, `Ordering`, and the traits the compiler relies on. 100% proven, 0 trusted lines.

## API

### `T.MIN, T.MAX`

```keel
T.MIN, T.MAX
```

Limits for every integer type `T`, e.g. `u32.MAX == 4294967295`.

### `Ordering`

```keel
pub enum Ordering { Less, Equal, Greater }
```

Result of a comparison.

### `Eq`

```keel
pub trait Eq {
    fn eq(&self, other: &Self) -> bool
    law reflexive(a: Self): a.eq(&a)
    law symmetric(a: Self, b: Self): a.eq(&b) == b.eq(&a)
    law transitive(a: Self, b: Self, c: Self): a.eq(&b) && b.eq(&c) ==> a.eq(&c)
}
```

Equality: `==` in compiled code calls `eq` (keel-generics(7) OPERATORS AND EQUALITY). std implements it for every integer type and `bool`, as the machine compares.

### `Ord`

```keel
pub trait Ord {
    fn cmp(&self, other: &Self) -> Ordering
    law antisymmetric(a: Self, b: Self): (a.cmp(&b) == Less) == (b.cmp(&a) == Greater)
    law transitive(a: Self, b: Self, c: Self):
        a.cmp(&b) == Less && b.cmp(&c) == Less ==> a.cmp(&c) == Less
    law consistent(a: Self, b: Self): (a.cmp(&b) == Equal) == a.eq(&b)
    law transitive_le(a: Self, b: Self, c: Self):
        a.cmp(&b) != Greater && b.cmp(&c) != Greater ==> a.cmp(&c) != Greater
}
```

A total order: `< <= > >=` call `cmp`. A type with `impl Ord` must have `impl Eq` too, and `consistent` ties them. `transitive_le` is what a sort needs (std.slice(3)): "at most" is transitive. It does not follow from the others, which say nothing about two elements that compare `Equal` without being `==`. std implements it for every integer type.

### In proofs

std.core's `eq` and `cmp` of the integers, and its other `=`-bodied functions (`min`, `max`), are visible in every module's proofs, where another module's functions are opaque (keel-modules(7)): `x.cmp(&y) == Less` means `x < y` wherever it is written, generic code at an integer type included. Like every law of std.core, Eq's and Ord's laws are facts in every module, through the prelude (keel-modules(7) PRELUDE).

### `Copy`

Not a trait you implement: a type is Copy when all its parts are (keel-types(7) COPY AND MOVE). It is written as a bound, `T: Copy`.

### `Drop`

```keel
pub trait Drop {
    fn drop(&mut self)
}
```

Called exactly once when an owned value is dropped (keel-ownership(7) DROP): at the end of its owner's scope, unless it moved. Its fields are dropped after it. An impl is for a struct or an enum, which is then not `Copy`. It is never called directly: `x.drop()` is `T0001`.

### `Hash`, `Default`

Hashing for std.map, and a default value: they come with the collections that need them.

### `min`

```keel
pub fn min<T: Ord>(a: T, b: T) -> T
    ensures result <= a && result <= b && (result == a || result == b)
```

Smaller of two values. Built in for the integers; a generic `min` over every `T: Ord` is not in std yet.

### `max`

```keel
pub fn max<T: Ord>(a: T, b: T) -> T
    ensures result >= a && result >= b && (result == a || result == b)
```

Larger of two values. Built in for the integers, as `min` is.

## SEE ALSO

[std.num(3)](std.num.3.md), [keel-generics(7)](keel-generics.7.md)
