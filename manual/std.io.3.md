---
title: std.io(3)
section: manual
man: "3"
summary: Console output, and later input, for hosted programs.
---

# std.io(3)

## NAME

std.io: console input and output for hosted programs

**Available:** W1 (print and println); `read_line` with KEEL-127

## SYNOPSIS

```keel
use std.io
```

## DESCRIPTION

Hosted targets only. A thin trusted layer over the runtime's `keel_write` and `keel_read`.

There is no prelude: a program that prints says `use std.io` and calls `io.println(...)`. Output goes to standard output (`eprintln`: standard error) as it is written, with no buffering visible to the program. Numbers are written in decimal, with a `-` for negative ones. None of these functions has a precondition, and none returns a value, so the prover needs nothing from a caller.

**In W1** the functions below are built into the compiler and the runtime: `print`, `println`, `print_u64`, `println_u64`, `print_i64`, `println_i64` and `eprintln`. A call is type-checked like any other: `io.println(5)` is `T0001`, and a name std.io does not have is `T0004` with a did-you-mean. Once modules arrive (KEEL-025), `std/io.kl` declares them in Keel over a `trusted extern` to the runtime, with the same behaviour.

## API

### `print`

```keel
pub fn print(s: str)
```

Prints the bytes of `s`, with nothing after them.




### `println`

```keel
pub fn println(s: str)
```

Prints `s` and a newline.

### `print_u64`

```keel
pub fn print_u64(n: u64)
```

Also `println_u64(n: u64)`, `print_i64(n: i64)`, `println_i64(n: i64)`: the number in decimal, and for the `ln` forms a newline after it.

### `eprintln`

```keel
pub fn eprintln(s: str)
```

Prints `s` and a newline to standard error.

### `read_line`

```keel
pub fn read_line(buf: &mut [u8]) -> Result<usize, IoError>
    ensures match result { Ok(n) => n <= buf.len, Err(_) => true }
```

Not built yet: standard input comes with KEEL-127, when std.io becomes `std/io.kl`.

**Files** are std.fs(3)'s since KEEL-110: `read_file` and `write_file`.

## EXAMPLES

```keel
use std.io
fn main() { io.println("hello, keel") }
```

## SEE ALSO

[std.str(3)](std.str.3.md), [std.fs(3)](std.fs.3.md)
