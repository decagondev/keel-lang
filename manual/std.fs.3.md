---
title: std.fs(3)
section: manual
man: "3"
summary: Reading and writing whole files on hosted targets.
---

# std.fs(3)

## NAME

std.fs: reading and writing whole files on hosted targets

**Available:** W7 (KEEL-110)

## SYNOPSIS

```keel
use std.fs.{read_file, write_file, FsError}
```

## DESCRIPTION

- **Hosted targets only.** It is Keel over five small C functions in keel's hosted runtime: open, size, read, write and close. A freestanding program that uses it fails to link.
- **Paths are `str`,** as the operating system reads them, relative to the working directory. A path that holds a zero byte is `Failed`, with no file opened.
- **Whole files only.** `read_file` reads the size the file had when it was opened: bytes appended after that are not read, and a file that shrinks while it is read is `Failed`. `write_file` creates the file or truncates it, then writes all of `data`.
- **Nothing is promised about contents.** The prover knows nothing of what is on disk, so neither function's contract says what was read or what the file now holds. A program that reads back what it wrote must check it.
- **Every loop in it is proven to end:** a read runs at most a file's size, and a write stops at the first call that writes nothing.

## API

### `FsError`

```keel
pub enum FsError {
    NotFound  // no such file, or a directory on the way does not exist
    Denied    // the operating system refused it
    NoMemory  // the allocator could not hold the file
    Failed    // anything else: a read or write error, a zero byte in the path, a file over 2^62 bytes
}
```

### `read_file`

```keel
pub fn read_file<A: Alloc>(a: &mut A, path: str) -> Result<Vec<u8>, FsError>
```

The bytes of the file at `path`.

### `write_file`

```keel
pub fn write_file(path: str, data: &[u8]) -> Result<(), FsError>
```

`data` as the whole of the file at `path`. On `Err` the file may hold part of `data`.

## EXAMPLES

<!-- test: check W7 -->
```keel
use std.fs.{read_file, write_file, FsError}
use std.alloc.{SysAlloc}
use std.vec.{Vec}

/// Copies one file to another: 0, or 1 if either failed.
fn copy(from: str, to: str) -> i32 {
    var heap = SysAlloc.new()
    let read: Result<Vec<u8>, FsError> = read_file(&mut heap, from)
    match read {
        Ok(bytes) => match write_file(to, bytes.as_slice()) {
            Ok(_) => 0
            Err(_) => 1
        }
        Err(_) => 1
    }
}
```

## SEE ALSO

[std.io(3)](std.io.3.md), [std.vec(3)](std.vec.3.md), [std.str(3)](std.str.3.md)
