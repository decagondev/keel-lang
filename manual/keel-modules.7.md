---
title: keel-modules(7)
section: manual
man: "7"
summary: Files are modules. Covers use, pub, packages and the prelude.
---

# keel-modules(7)

## NAME

keel-modules: organizing code

**Available:** single module W1 (names in a module: KEEL-020), multi-module W3

## DESCRIPTION

- **One file is one module.** `src/net/ipv4.kl` is module `net.ipv4`. Every `.kl` file under `src/` is a module of the package, found by its path. A module name is its path's segments, each a name (keel-lexical(7)).
- A **package** is a directory with a `keel.toml`. Its sources live in `src/`. Its **root** is `src/main.kl` (a program) or `src/lib.kl` (a library). The root uses the other modules, and no module uses the root.
- Items are private to their module unless marked `pub`. A struct's fields and an `impl`'s methods are private too unless marked `pub`.
- A single file given on the command line (`keel prove a.kl`) is a package of one module.

## USE

```keel
use std.io                    // refer to items as io.println
use std.mem.{swap, replace}   // bring names in directly
```

- `use a.b` imports module `a.b` under its last name: its items are `b.x`, `b.T`, `b.T.Variant`. The module must exist (`N0001`, with the closest module name suggested).
- `use a.b.{x, y}` imports items `x` and `y` of module `a.b` as names of this module. An imported name is in the module's one namespace, so importing a name the module defines, or importing one name twice, is `N0002`.
- An item another module names, by `b.x` or in `{x}`, must be `pub`: otherwise `N0003`, at the name. So must a field read or written, or given in a struct literal or pattern, and a method called, from another module.
- **Import cycles** are an error, `N0004`, reported once at the `use` that closes the cycle, with the cycle in the message (`a -> b -> a`). Move what both modules need into a third.
- There are no glob imports, so the origin of every name is visible at the top of the file. Items within a module may appear in any order.
- Which module a file is, and what it imports, does not depend on the order the files are found in.

## PROOFS ACROSS MODULES

A module sees another's items through their contracts, as a caller always does (keel-contracts(7)). Two things are visible only where they are defined:

- **A `spec fn`'s body** is opaque in other modules: a call there is a value of the function and nothing more, unless the proof says `reveal f` (keel-spec(7)). A pure `fn`'s body is never visible outside its module.
- **A `pub` law** is proven where it is written. Every module that `use`s its module, directly, then knows it as a fact: for every value of its parameters, its rule holds. A law without `pub` is a fact nowhere: it documents and checks its own module.

**The prelude's module.** std.core is every module's through the prelude, so its laws are facts in every proof, as if each module used it. Its `=`-bodied functions, such as the integers' `eq` and `cmp`, are visible in every proof too, as if revealed (std.core(3)): `x.cmp(&y) == Less` means `x < y` wherever it is written.

## NAMES IN A MODULE

A name is looked up in this order, and the first match wins:

1. the blocks around it, innermost first (`let`, `var`, `ghost let`, `for` variables, quantifier variables and match pattern bindings);
2. the function's parameters, or a law's;
3. the module's items and `use` imports;
4. the prelude and the built-in names (below).

Items, imports, types and values share **one namespace**: two of them with the same name in one module is `N0002`, and so are two parameters, fields, variants or pattern bindings with the same name. Until it is fixed, a name defined twice refers to neither definition, and its uses get no further errors, so the result does not depend on which one comes first. Items may appear in any order, so a function can call one defined below it. A local is visible from the statement after its `let`, not in its own initializer. A local may shadow another local or an item; shadowing a parameter is allowed but warned about (`W0003`), because `old(x)` would no longer mean the parameter.

Some names are only valid in certain places:

| Name | Valid in |
|---|---|
| `result` | `ensures` (`N0006` elsewhere) |
| `old(e)` | `ensures` and loop `invariant` (`N0005` elsewhere) |
| `self` | a method that takes `self`, `&self` or `&mut self`; a struct's `invariant`; a type alias's `where` (`N0007` elsewhere) |
| a struct's fields, by bare name | that struct's `invariant` |
| `expect` | `test` blocks |

**Enum variants** are written `Shape.Circle`, or just `Circle` where the expected type is that enum (keel-types(7)). The bare form is decided by the type checker, so a bare name that is not in scope but is the name of a variant of some enum in scope is not an error here. `Some`, `None`, `Ok` and `Err` are in the prelude themselves, so they always work bare. In a pattern, a bare name that refers to a variant or a `const` matches that value; any other bare name binds a new variable.

When a name is unknown (`N0001`), the message suggests the visible name closest to it: one typo away for names of up to four characters, two for longer ones, where a swap of two neighbouring letters counts as one. It suggests nothing when two names are equally close. After a syntax error that loses a whole item, unknown-name errors wait until it is fixed, since the lost item might have defined them.

## PRELUDE

Every module implicitly imports `std.core`, `std.option` and `std.result`:

- from `std.core`: `Ordering`, the traits `Eq`, `Ord`, `Copy`, `Int`, `Drop`, `Hash` and `Default`, and `min`, `max`;
- from `std.option`: `Option`, `Some`, `None`;
- from `std.result`: `Result`, `Ok`, `Err`.

**Built-in names** need no import at all: the types `i8 i16 i32 i64 isize u8 u16 u32 u64 usize bool str`, the spec-only types `int nat seq set map` (keel-types(7)), the functions `panic` and `unreachable` (keel-functions(7)), `size_of` and `align_of` (keel-layout(7)), and the trusted-only functions `slice_from_raw` and `slice_from_raw_mut` (keel-trusted(7)).

## DIAGNOSTICS

`N0001` unknown name, `N0002` duplicate definition, `N0003` private item, `N0004` import cycle, `N0005` `old` outside a postcondition, `N0006` `result` outside `ensures`, `N0007` `self` outside a method. `W0003` parameter shadowed.

## SEE ALSO

[keel.toml(5)](keel.toml.5.md), [std(3)](std.3.md)
