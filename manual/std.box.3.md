---
title: std.box(3)
section: manual
man: "3"
summary: A single owned heap value.
---

# std.box(3)

## NAME

std.box: a single owned heap value

**Available:** W4

## SYNOPSIS

```keel
use std.box.{Box}
```

## DESCRIPTION

`Box<T>` owns one `T` on the heap. In proofs it is just a `T`: `b.view()` is the value it holds, and two boxes holding equal values are equal. A `Box` is not `Copy`. It drops its value and frees its memory when it is dropped (keel-ownership(7) DROP). `T` may not hold a reference (keel-ownership(7), rule 4: `O0005`).

## API

### `Box.new`

```keel
pub fn Box.new<A: Alloc>(a: &mut A, v: T) -> Result<Box<T>, AllocError>
    ensures match result { Ok(b) => b.view() == v, Err(_) => true }
```

`v` is dropped if there is no memory for it.

### `view`

```keel
pub spec fn view(&self) -> T
```

### `get`

```keel
pub fn get(&self) -> &T
    ensures *result == self.view()
```

### `set`

```keel
pub fn set(&mut self, v: T)
    ensures self.view() == v
```

The old value is dropped.

### `into_inner`

```keel
pub fn into_inner(self) -> T
    ensures result == self.view()
```

Frees the box and returns the value.

## SEE ALSO

[std.alloc(3)](std.alloc.3.md), [std.vec(3)](std.vec.3.md)
