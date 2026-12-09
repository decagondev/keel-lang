---
title: std.alloc(3)
section: manual
man: "3"
summary: Allocator capability and the system allocator.
---

# std.alloc(3)

## NAME

std.alloc: allocator capability and the system allocator

**Available:** W4 (`Alloc`, `SysAlloc`, `AllocError`). Allocators of your own, and `BumpAlloc`, come with trusted code (keel-trusted(7), W5).

## SYNOPSIS

```keel
use std.alloc.{Alloc, SysAlloc, AllocError}
```

## DESCRIPTION

There is no global allocator. Code that allocates takes an allocator as a parameter, `a: &mut A` with `A: Alloc`, so what may allocate says so in its signature. Running out of memory is a value (`AllocError`), not a crash: every function that allocates returns a `Result`.

Memory is given back when what holds it is dropped (keel-ownership(7) DROP): a `Vec` or a `Box` frees its buffer by itself, through the allocator it came from. Nothing needs freeing by hand, and nothing can be freed twice.

## API

### `Alloc`

```keel
pub trait Alloc {
}
```

What an allocator is. In W4 only std implements it (`impl Alloc for T` outside std is `T0001`): an allocator of your own needs trusted code to hand out memory, which comes with W5.

### `SysAlloc`

```keel
pub struct SysAlloc
pub fn SysAlloc.new() -> SysAlloc
```

The system's allocator: the C `malloc` and `free` of a hosted program. Holding one is the capability to allocate.

### `AllocError`

```keel
pub enum AllocError {
    OutOfMemory
}
```

## EXAMPLES

<!-- test: run W4 -->
```keel
use std.alloc.{SysAlloc}
use std.vec.{Vec}
use std.io

fn main() {
    var heap = SysAlloc.new()
    var v: Vec<u32> = Vec.new()
    let pushed = v.push(&mut heap, 7)
    if pushed.is_ok() { io.println_u64(v.len() as u64) }
} // v is dropped: its buffer goes back to the system
```

## NOTES

The trusted code of alloc, box and vec together is at most 300 lines, all of it in the C the compiler writes for them (keel-trusted(7)).

## SEE ALSO

[std.box(3)](std.box.3.md), [std.vec(3)](std.vec.3.md), [keel-ownership(7)](keel-ownership.7.md)
