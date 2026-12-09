---
title: std.result(3)
section: manual
man: "3"
summary: Results of operations that can fail.
---

# std.result(3)

## NAME

std.result: results of operations that can fail

**Available:** W3

## SYNOPSIS

```keel
// std.result is in the prelude
```

## DESCRIPTION

`Result<T, E>` is `Ok(value)` or `Err(error)`. Use `?` to propagate errors. In the prelude.

## API

### `Result`

```keel
pub enum Result<T, E> { Ok(T), Err(E) }
```

Declared by the compiler, in the prelude; its methods are Keel, in `std/result.kl`.

### `is_ok`

```keel
pub fn is_ok(&self) -> bool
    ensures result == match *self { Ok(_) => true, Err(_) => false }
```

### `is_err`

```keel
pub fn is_err(&self) -> bool
    ensures result == match *self { Ok(_) => false, Err(_) => true }
```

### `unwrap`

```keel
pub fn unwrap(self) -> T
    requires match self { Ok(_) => true, Err(_) => false }
    ensures Ok(result) == self
```

Proven-safe unwrap: the caller proves the value is `Ok` (`V0001` otherwise).

### `unwrap_or`

```keel
pub fn unwrap_or(self, d: T) -> T
    ensures match self { Ok(v) => result == v, Err(_) => result == d }
```

### `ok`

```keel
pub fn ok(self) -> Option<T>
    ensures match self { Ok(v) => result == Some(v), Err(_) => result == None }
```

## EXAMPLES

```keel
fn load(p: str) -> Result<Config, Error> {
    let text = read_file(p)?
    parse(text)
}
```

## SEE ALSO

[std.option(3)](std.option.3.md)
