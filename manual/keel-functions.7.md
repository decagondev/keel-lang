---
title: keel-functions(7)
section: manual
man: "7"
summary: Declaring functions and methods, expression bodies, main, and function modes.
---

# keel-functions(7)

## NAME

keel-functions: functions, methods and entry points

**Available:** W1 (methods W3)

## SYNOPSIS

```keel
fn name(param: Type, ...) -> Ret
    requires P
    ensures Q
{ body }

fn name(param: Type) -> Ret = expr
```

## DESCRIPTION

Parameter and return types are always written. Local types are inferred. A function whose body is a single expression uses `= expr`. **Prefer it whenever the body fits on one or two lines** (see [keel-style(7)](keel-style.7.md)).

The last expression of a block is its value, so `return` is only needed for early exits.

## METHODS

```keel
impl Ring {
    pub fn len(&self) -> usize = self.len
    pub fn clear(&mut self) { self.len = 0 }
}
r.len()
```

`&self` borrows, `&mut self` borrows exclusively, and `self` takes ownership.

- **Where:** an `impl Type { ... }` block for a struct or enum of the same module. `impl Trait for Type` gives a type a trait's methods (keel-generics(7) TRAITS), from W4.
- **`self`** is a `Type` for `self`, a `&Type` for `&self` and a `&mut Type` for `&mut self`. Fields read through it (`self.len`) whatever it is.
- **Calling** `r.m(a, b)` passes `r` as `self`, borrowing it as the method asks. For `&mut self`, `r` must be a place that may change, as for an assignment: a `var`, or something reached through `&mut` (`T0006` otherwise). A value reached through `&` gives only `&self`.
- **A function without `self`** in the block is called on the type: `Ring.new()`.
- **Two methods with one name** in a type's `impl` blocks are `N0002`, and so is a method named as a field. An unknown method is `T0004`, with a did-you-mean.

## MODES

| Form | Compiled? | Verified? | Use |
|---|---|---|---|
| `fn` | yes | yes | normal code |
| `spec fn` | no | must terminate | mathematical definitions for contracts |
| `lemma` | no | yes | proven facts to help other proofs |
| `trusted fn` | yes | **no**: contract assumed | hardware, FFI, asm |

**Pure functions** (`fn` with no `&mut` parameters and no trusted calls with effects) can be called inside contracts and laws. A pure function with an `=` body is *transparent* in its own module: specs there can see its definition. Elsewhere only its contract is visible.

## ENTRY POINT

```keel
fn main()                              // exit code 0
fn main() -> i32                       // exit code
fn main(args: &[str]) -> i32           // with arguments
```

- **`fn main()`** exits with status 0 when it returns.
- **`fn main() -> i32`** exits with its value.
- **`fn main(args: &[str]) -> i32`** also gets the program's arguments, the program's own name first, as `args[0]`. Each argument is a `str`, so each must be UTF-8: before `main` runs, an argument that is not stops the program with `keel: an argument is not UTF-8` and status 2. (KEEL-110: these two forms were documented before they were built.)
- **Any other `main`** is not an entry point: `keel build` and `keel run` say the program has none (`C0002`).

Freestanding programs (keel-build(1) TARGETS) have no `main`: it is `C0003` there. They export an entry point with `@export("kmain")`.

## TERMINATION

Every function must terminate. Recursive functions need `decreases`:

<!-- test: check W2 -->
```keel
fn gcd(a: u64, b: u64) -> u64
    decreases b
= if b == 0 { a } else { gcd(b, a % b) }
```

Exemptions: functions returning `never`, and functions marked `@may_diverge`. Neither may be called from specs. A function that calls a `@may_diverge` function must itself be `@may_diverge` or return `never`, so possible non-termination is always visible in signatures and in `keel audit`.

## BUILT-INS

`panic(msg: str) -> never`, `unreachable() -> never` (requires a proof it is never reached: V0014), and in test blocks only, `expect(cond: bool)`: a run-time check that stops the test when false, assumed by the proof after it (keel-test(1)). In trusted code only (keel-trusted(7)): `slice_from_raw(p: *T, n: usize) -> &[T]` and `slice_from_raw_mut(p: *mut T, n: usize) -> &mut [T]`, the slice of the `n` elements at `p`. Anywhere: `size_of::<T>()` and `align_of::<T>()`, the size and alignment of a C-layout type as `usize` constants (keel-layout(7)).

## SEE ALSO

[keel-contracts(7)](keel-contracts.7.md), [keel-spec(7)](keel-spec.7.md), [keel-generics(7)](keel-generics.7.md)
