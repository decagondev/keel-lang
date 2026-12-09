---
title: std(3)
section: manual
man: "3"
summary: The Keel standard library.
---

# std(3)

## NAME

std: the Keel standard library

## DESCRIPTION

Every public function has a contract. You never need to read std's source to know what a function does, because the contract says so precisely and the compiler has proven the body against it. About 95% of std is proven. The trusted remainder is listed by `keel audit` in the std package.

| Module | Contents |
|---|---|
| [std.core](std.core.3.md) | prelude: limits, Ordering, Eq, Ord, Copy, Drop, Hash |
| [std.option](std.option.3.md) | prelude: Option |
| [std.result](std.result.3.md) | prelude: Result |
| [std.num](std.num.3.md) | checked, wrapping, saturating, truncating math |
| [std.mem](std.mem.3.md) | swap, replace, take, size_of |
| [std.slice](std.slice.3.md) | verified search and sort |
| [std.spec](std.spec.3.md) | seq, set, map and lemmas (proof-only) |
| [std.alloc](std.alloc.3.md) | allocator capability |
| [std.box](std.box.3.md) | owned heap value |
| [std.vec](std.vec.3.md) | growable array |
| [std.str](std.str.3.md) | UTF-8 text and parsing |
| [std.map](std.map.3.md) | verified HashMap |
| [std.io](std.io.3.md) | console output (hosted) |
| [std.fs](std.fs.3.md) | whole files (hosted) |
| [std.mmio](std.mmio.3.md) | device registers |
| [std.sync](std.sync.3.md) | atomics and locks (W8) |

## LAYERING

`core` ← `option`, `result`, `num`, `mem`, `spec` ← `slice` ← `alloc` ← `box`, `vec` ← `str`, `map` ← `io`. `mmio` depends only on `core`. Freestanding programs (keel-build(1) TARGETS) can use everything except `io`, and nothing that allocates: no `vec` or `box` until a freestanding allocator exists.

## SEE ALSO

[keel-modules(7)](keel-modules.7.md)
