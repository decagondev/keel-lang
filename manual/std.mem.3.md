---
title: std.mem(3)
section: manual
man: "3"
summary: Moving values around safely.
---

# std.mem(3)

## NAME

std.mem: moving values around safely

**Available:** W4 (`swap`, `replace`, `drop`). `take` comes with `Default` (std.core(3)), and `size_of` and `align_of` with layout (keel-layout(7), W5).

## SYNOPSIS

```keel
use std.mem
```

## DESCRIPTION

Small, proven utilities for values behind `&mut`. Each is generic and written in Keel, with nothing trusted. A value may move out of `*r` when the next statement puts one back (keel-ownership(7) MOVES), and these functions are made of exactly that.

## API

### `swap`

```keel
pub fn swap<T>(a: &mut T, b: &mut T)
    ensures *a == old(*b) && *b == old(*a)
```

### `replace`

```keel
pub fn replace<T>(dst: &mut T, v: T) -> T
    ensures result == old(*dst) && *dst == v
```

What was behind `dst`, with `v` there instead. To take a vector out of a struct, `mem.replace(&mut s.items, Vec.new())`.

### `drop`

```keel
pub fn drop<T>(x: T)
```

Takes `x` and lets it go: its `Drop` runs now, not at the end of its scope (keel-ownership(7) DROP).

## EXAMPLES

<!-- test: check W4 -->
```keel
use std.mem

fn rotate(a: &mut u32, b: &mut u32, c: &mut u32)
    ensures *a == old(*b) && *b == old(*c) && *c == old(*a)
{
    mem.swap(a, b)
    mem.swap(b, c)
}
```

## SEE ALSO

[keel-ownership(7)](keel-ownership.7.md), [std.num(3)](std.num.3.md)
