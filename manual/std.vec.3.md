---
title: std.vec(3)
section: manual
man: "3"
summary: Growable arrays, specified as mathematical sequences.
---

# std.vec(3)

## NAME

std.vec: growable arrays, specified as mathematical sequences

**Available:** W4 (`as_mut_slice` comes later)

## SYNOPSIS

```keel
use std.vec.{Vec}
```

## DESCRIPTION

`Vec<T>` is modelled in proofs as `seq<T>`: `v.view()` is the sequence of its elements, and every operation's contract is stated against it. So code using `Vec` is proven without ever reasoning about pointers, and two vectors with the same elements are equal. A `Vec` is not `Copy`. When it is dropped, its elements are dropped in order and its buffer is freed (keel-ownership(7) DROP). `T` may not hold a reference (keel-ownership(7), rule 4: `O0005`).

## API

### `Vec.new`

```keel
pub fn Vec.new() -> Vec<T>
    ensures result.view() == seq.empty()
```

Does not allocate.

### `Vec.with_capacity`

```keel
pub fn Vec.with_capacity<A: Alloc>(a: &mut A, n: usize) -> Result<Vec<T>, AllocError>
    ensures match result { Ok(v) => v.view() == seq.empty(), Err(_) => true }
```

Room for `n` elements before the first push needs more.

### `view`

```keel
pub spec fn view(&self) -> seq<T>
```

### `len`

```keel
pub fn len(&self) -> usize
    ensures result == self.view().len
```

### `push`

```keel
pub fn push<A: Alloc>(&mut self, a: &mut A, x: T) -> Result<(), AllocError>
    ensures result.is_ok() ==> self.view() == old(self.view()).push(x)
    ensures result.is_err() ==> self.view() == old(self.view())
```

When there is no memory for `x`, it is dropped and the vector is unchanged.

### `pop`

```keel
pub fn pop(&mut self) -> Option<T>
    ensures old(self.view()).len == 0 ==> result.is_none() && self.view() == old(self.view())
    ensures old(self.view()).len > 0 ==>
        result == Some(old(self.view())[old(self.view()).len - 1]) &&
        self.view() == old(self.view())[0..old(self.view()).len - 1]
```

### `get`

```keel
pub fn get(&self, i: usize) -> &T
    requires i < self.view().len
    ensures *result == self.view()[i]
```

### `set`

```keel
pub fn set(&mut self, i: usize, x: T)
    requires i < self.view().len
    ensures self.view() == old(self.view()).update(i, x)
```

The old element is dropped.

### `replace`

```keel
pub fn replace(&mut self, i: usize, x: T) -> T
    requires i < self.view().len
    ensures result == old(self.view())[i] && self.view() == old(self.view()).update(i, x)
```

Element `i` replaced by `x`, and the old one moved out to the caller instead of dropped (KEEL-132). How a value that owns memory leaves the middle of a `Vec`: std.map(3)'s `remove` takes a value out this way.

### `as_slice`

```keel
pub fn as_slice(&self) -> &[T]
    ensures seq.of(*result) == self.view()
```

## EXAMPLES

<!-- test: check W4 -->
```keel
use std.alloc.{Alloc}
use std.vec.{Vec}

fn two<A: Alloc>(a: &mut A) -> u32 {
    var v: Vec<u32> = Vec.new()
    let first = v.push(a, 1)
    let second = v.push(a, 2)
    if first.is_ok() && second.is_ok() {
        assert v.view().len == 2
        return *v.get(1) // proven: index 1 is there, and it is 2
    }
    0
}
```

## SEE ALSO

[std.alloc(3)](std.alloc.3.md), [std.box(3)](std.box.3.md), [std.slice(3)](std.slice.3.md), [std.spec(3)](std.spec.3.md)
