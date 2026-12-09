---
title: std.option(3)
section: manual
man: "3"
summary: Optional values.
---

# std.option(3)

## NAME

std.option: optional values

**Available:** W3

## SYNOPSIS

```keel
// std.option is in the prelude
```

## DESCRIPTION

`Option<T>` is either `Some(value)` or `None`. In the prelude.

## API

### `Option`

```keel
pub enum Option<T> { Some(T), None }
```

Declared by the compiler, in the prelude; its methods are Keel, in `std/option.kl`.

### `is_some`

```keel
pub fn is_some(&self) -> bool
    ensures result == (*self != None)
```

### `is_none`

```keel
pub fn is_none(&self) -> bool
    ensures result == (*self == None)
```

### `unwrap_or`

```keel
pub fn unwrap_or(self, d: T) -> T
    ensures match self { Some(v) => result == v, None => result == d }
```

### `unwrap`

```keel
pub fn unwrap(self) -> T
    requires self != None
    ensures Some(result) == self
```

There is no panicking unwrap: you must prove the value is present (`V0001` otherwise).

### `ok_or`

```keel
pub fn ok_or<E>(self, e: E) -> Result<T, E>
    ensures match self { Some(v) => result == Ok(v), None => result == Err(e) }
```

Converts to a `Result`, with `e` as the error when there is no value.

## EXAMPLES

```keel
let v = find(&xs, 8).unwrap_or(0)   // an Option<usize>
```

## SEE ALSO

[std.result(3)](std.result.3.md), [keel-control(7)](keel-control.7.md)
