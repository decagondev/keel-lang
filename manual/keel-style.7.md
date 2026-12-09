---
title: keel-style(7)
section: manual
man: "7"
summary: The house style. Three lines beat ten, contracts are documentation, and keel fmt decides layout.
---

# keel-style(7)

## NAME

keel-style: how idiomatic Keel looks

## RULES

1. **Three lines beat ten.** If a shorter version is just as clear, it is the correct version.
2. **The contract is the documentation.** Don't write a comment that repeats `requires` or `ensures`. Use `///` for intent, units and examples.
3. **Use `= expr` bodies** for one- and two-line functions.
4. **Prefer `for` over `while`.** Bounds and termination come for free.
5. **Put facts in types.** A struct `invariant` or a refinement type beats repeating the same `requires` in ten functions.
6. **Name laws as sentences**: `no_lock_while_open`, `pop_after_push_returns_value`.
7. **Keep trusted code under 10 lines per function**, with a contract a reviewer can check by eye.
8. **Make imports explicit**: `use std.io`, then `io.println`. No renaming.
9. **Layout is not a style choice.** Run `keel fmt`. It has no options.

## GOOD AND BAD

```keel
// Bad: ten lines, a comment that repeats the code, a flag variable
/// Returns true if x is between lo and hi inclusive.
fn in_range(x: u32, lo: u32, hi: u32) -> bool {
    var ok = false
    if x >= lo {
        if x <= hi {
            ok = true
        }
    }
    return ok
}

// Good
fn in_range(x: u32, lo: u32, hi: u32) -> bool = lo <= x <= hi
```

## NAMING

`snake_case` for functions, variables, modules and laws. `PascalCase` for types, traits and variants. `UPPER_CASE` for constants.

## SEE ALSO

[keel-fmt(1)](keel-fmt.1.md), [keel-proving(7)](keel-proving.7.md)
