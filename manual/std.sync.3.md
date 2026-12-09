---
title: std.sync(3)
section: manual
man: "3"
summary: Atomics and spin locks (planned).
---

# std.sync(3)

## NAME

std.sync: atomics and spin locks (planned)

**Available:** W8 (design)

## SYNOPSIS

```keel
use std.sync
```

## DESCRIPTION

Planned in ticket KEEL-121/KEEL-122. `Atomic<T>` offers `load`, `store` and `compare_exchange` with a documented memory-ordering subset. `SpinLock<T>` grants `&mut T` access inside `with_lock`, and its lock invariant is available in proofs.

## API

### `with_lock`

```keel
pub fn with_lock<R>(&self, f: fn(&mut T) -> R) -> R
    effects(!irq)
```

Runs `f` with exclusive access.

## SEE ALSO

[keel-effects(7)](keel-effects.7.md)
