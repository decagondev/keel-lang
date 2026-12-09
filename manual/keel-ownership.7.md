---
title: keel-ownership(7)
section: manual
man: "7"
summary: Moves, borrows, second-class references, drop and allocation.
---

# keel-ownership(7)

## NAME

keel-ownership: memory safety without a garbage collector or lifetimes

**Available:** W4

## RULES

1. Every value has **one owner**. Passing or assigning a value **moves** it, and the old name can no longer be used, unless its type is `Copy` (keel-types(7) COPY AND MOVE): every part plain data, with no `&mut` and nothing that owns memory. Then it is copied.
2. `&x` lends **shared, read-only** access. Any number may exist at once.
3. `&mut x` lends **exclusive** access. While it is in use, `x` cannot be touched any other way.
4. References are **second-class**: they may be parameters, local variables and return values, but **never stored in struct fields, enum payloads you declare, arrays or globals**. A type that contains a reference (`str`, `Option<&T>`, `&[T]`) is second-class too: you can return it, match on it and pass it, but not store it.
5. A returned reference always borrows from the **first** reference parameter (`self` in methods). Returning a reference derived from any other parameter is an error.
6. Owned values are **dropped** at the end of their scope, in reverse order of declaration, exactly once (see DROP).

Rules 4 and 5 are why Keel has no lifetime annotations.

## EXAMPLES

```keel
let v: Vec<u8> = Vec.new()
let w = v                   // v moved into w: a Vec is not Copy
v.len()                     // error[O0001]: use of moved value `v`

var n = 1
let r = &mut n
n += 1                      // error[O0003]: `n` is mutably borrowed by `r`
*r += 1                     // ok

fn first(a: &[u32]) -> &u32
    requires a.len > 0
= &a[0]                     // ok: borrows from a, the first reference parameter

match map.get(&key) {       // Option<&V> is fine as a temporary
    Some(v) => use_value(v)
    None    => {}
}
```

Borrows end at their last use, not at the end of the block.

## MOVES

A value of a type that is not `Copy` moves when it is used as a value:

- assigned or bound (`let w = v`, `w = v`), passed as an argument, returned, or put into a struct, an enum variant or an array;
- bound by value in a `match` arm: the payload moves out of the subject.

Reading a field moves only that field: `r.buf` moved leaves `r.len` usable, but not `r` as a whole. Assigning a whole new value to a moved variable makes it usable again. A loop that moves a value its next iteration uses is `O0001` at the second use.

These do not move: borrowing (`&v`, `&mut v`), `.len`, comparing a variant in a `match` test, and any use in ghost or spec code. A `&mut` passed directly as an argument is **lent again**, not moved, so `f(r)` twice with `r: &mut T` is fine; `let s = r` moves `r`.

A value cannot be moved out of a place that would be left without one: through a reference (`*p`) or out of an array element (`a[i]`). That is `O0007`; borrow it, or move the whole array. Unless the same statement or the next one puts a value back there: `let t = *p` then `*p = v` (or `*p = f(*p)`). Nothing runs in between and nothing unwinds, so the place is never seen empty, and reading it before the value is back is `O0001`. That is how std.mem(3)'s `swap` and `replace` are written, in Keel, with nothing trusted.

**Raw pointers** (`*T`, `*mut T`, keel-trusted(7)) are Copy values that borrow nothing: taking `&x as *T` borrows `x` only for that expression, and nothing about the pointer is checked afterwards. Reading or writing through one is trusted code's, and needs a Copy `T`.

## BORROWS

`&p` and `&mut p` **lend** the place `p`. The loan lasts as long as the reference, or anything made from it, can still be used: a copy of it, a reference taken through it (`&mut (*r).f`), an `Option<&T>` built from it, a payload bound from such an `Option`, and a reference a call returns when the loan's reference was its first reference argument. A loan ends at the last use of all of these, not at the end of the block.

While a loan of `p` lasts, a place that overlaps `p` (`p` itself, a part of it, or what contains it; see PLACES) may be used only as follows:

| The loan | Allowed meanwhile | Not allowed |
|---|---|---|
| `&p` (shared) | reading it, and more `&` | `&mut` of it (`O0002`); moving it or assigning to it (`O0004`) |
| `&mut p` (exclusive) | nothing but through the reference itself | any other borrow of it (`O0002`); any other use: read, write or move (`O0003`) |

Using the reference itself is always fine: `*r = 1` while `r` lends `n`. So is passing it on, which lends it again for the call. Passing or copying a `&mut` reference `r` is a new `&mut` borrow of `*r`, though, so it must not overlap a live loan taken through `r`: after `let s = &*r`, `bump(r)` while `s` is still used is `O0002`, since `bump` may change what `s` reads.

**Calls.** A call's arguments are lent while the call runs, so `f(&mut a, &a)` is `O0002`. They are evaluated left to right, and a `&mut` argument lends from where it is written: in `f(&mut a, a.len)`, `a.len` reads `a` while it is already lent (`O0003`). Compute it first: `let n = a.len` then `f(&mut a, n)`. A reference the call returns borrows from the **first reference argument** and keeps that one lent, and whatever it borrowed, while the result is used (rule 5): after `let x = first(&v)`, `v` stays borrowed while `x` is used.

**What may not be stored** (rule 4, `O0005`). A **second-class** type is one that contains a reference: `&T`, `&mut T`, `&[T]`, `str`, and any struct, enum or array containing one, `Option<&T>` included. A second-class type may not be the type of a field of a struct you declare, a payload of an enum you declare, or an element of an array. Parameters, locals, temporaries and return values may be second-class.

**What may be returned** (rule 5, `O0006`). A function whose result is second-class may return only what it borrows from its **first reference parameter**: the first parameter whose type is second-class (`self` in a `&self` or `&mut self` method). That covers the parameter itself, a reference taken through it, and the result of a call whose first reference argument is it. A reference to a local, to another parameter, or with no source at all is `O0006`; a constant (`"text"`) borrows nothing and may be returned, and so may what std.mmio(3)'s `at` returns, a device's registers, which borrow nothing either.

## PLACES

What can be moved out of, borrowed and assigned is a **place**: a variable, a field of a place (`r.head`), an element of an array or slice place (`a[i]`), or what a reference points at (`*p`).

- **Fields are separate.** `&mut r.head` and `&mut r.len` do not conflict, and moving `r.buf` out leaves `r.head` usable.
- **Elements are not.** `a[i]` with any index stands for the whole of `a`: `&mut a[0]` and `&a[1]` conflict, since telling indices apart needs a proof the checker does not do.
- **Ghost and spec code are not checked.** They never run, so they neither move nor borrow: an `assert` or an `ensures` may name a moved variable.

## DROP

A value is **dropped** when its owner goes and nothing has moved it out: its `Drop` impl runs, if its type has one, and then its parts are dropped. Each value is dropped **exactly once**, or moved; never both, never twice, never forgotten. Only a value whose type needs dropping is affected: one with an `impl Drop` (std.core(3)), or containing one (`Box` and `Vec` from W4). Everything else is plain data, and dropping it does nothing.

**When.**

- A variable, at the end of the block that declared it, in **reverse order** of declaration. That includes leaving the block early with `return`, `break` or `continue`, and a match arm's bindings at the end of the arm. Parameters are dropped when the function returns, after its locals.
- A **temporary**, a value made and not bound (`make().len`, `&make()`, `make()` as a statement, `let _ = make()`, the subject of `match make()`), at the end of the statement it is in. In a condition of `if` or `while`, before the branch or the body runs.
- The **old value** of an assignment `x = v`, after `v` is computed and before `x` takes it. A variable that may have moved out is dropped only if it has not.
- A value that has **moved** is not dropped where it was: whoever has it now drops it. Moving into a function's parameter hands it to the function.

**Order inside a value.** Its own `drop` first, then the parts: a struct's fields in declaration order, the payloads of an enum's current variant in order, an array's elements from the first.

**Moving a part out.** Moving a field out (`let b = r.buf`) leaves the other fields to be dropped with `r`; `r` itself is not dropped as a whole. A match arm that binds part of a value by value (`Pair(a, _) => ...`) moves the whole value into the arm: what it binds is the arm's, and the parts it ignores with `_` are dropped at the end of the arm. A type with its own `impl Drop` cannot be taken apart (`O0007`): its `drop` needs all of it. Move or borrow it whole. Such an arm cannot have a guard either: the arms after it would test what it moved (`O0001`).

**When it depends.** If a value moves on one path and not on another (`if c { consume(x) }`), it is dropped at the end of its block only on the path where it did not move. The compiler keeps a flag for it, when it must, at run time.

**Never directly.** `x.drop()` is `T0001`: the value would be dropped again when it goes. A function that takes a value and lets it go, `std.mem.drop(x)`, comes with std.mem (KEEL-091). A type that needs dropping is not `Copy` (keel-types(7) COPY AND MOVE), so `[x; n]` of one is `T0001`: it would copy it.

<!-- test: run W4 -->
```keel
use std.io

struct Noisy {
    id: u8
}

impl Drop for Noisy {
    fn drop(&mut self) {
        io.println_u64(self.id as u64)
    }
}

fn consume(n: Noisy) {
    io.println("consumed")
}

fn main() {
    let a = Noisy { id: 1 }
    let b = Noisy { id: 2 }
    consume(b) // prints consumed, then 2: consume drops it
    let c = Noisy { id: 3 }
} // prints 3, then 1: reverse order; b has moved
```

## PATTERNS FOR WHAT YOU CANNOT STORE

| Instead of | Use |
|---|---|
| Struct holding `&[T]` or `str` | Pass the slice as a parameter to each method, or own the data (`Vec<T>`, `StrBuf`) |
| Iterator borrowing a collection | `for i in 0..v.len()` with indices |
| Graph of references | Arena of nodes plus `usize` indices |
| Callback with captured refs | Function taking an explicit context parameter |

## WHY

With no shared mutable references, the prover treats `&mut T` as "a value goes in, a value comes out". It never reasons about pointers, aliasing or a heap. This is what keeps Keel's proofs short and fast.

## ALLOCATION

There is no global allocator. Code that allocates takes one explicitly (`a: &mut A` with `A: Alloc`), and gets a `Result`: running out of memory is a value. What owns memory, a `Vec` or a `Box`, gives it back when it is dropped (DROP above), so it is never freed by hand, twice, or never. Neither may hold a reference (rule 4). See [std.alloc(3)](std.alloc.3.md), [std.vec(3)](std.vec.3.md), [std.box(3)](std.box.3.md).

## DIAGNOSTICS

`O0001` use after move, `O0002` mutable borrow while shared-borrowed, `O0003` use while mutably borrowed, `O0004` move while borrowed, `O0005` reference stored in a data structure, `O0006` returned reference does not come from the first reference parameter, `O0007` move out of a reference, an array element, or a part of a value with its own `Drop`.

## SEE ALSO

[keel-types(7)](keel-types.7.md), [keel-contracts(7)](keel-contracts.7.md)
