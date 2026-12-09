---
title: keel-generics(7)
section: manual
man: "7"
summary: Generic functions and types, and traits with laws.
---

# keel-generics(7)

## NAME

keel-generics: generic code and traits

**Available:** W4. Type parameters on functions, structs, enums and `impl` blocks (KEEL-027); traits, their laws and `impl Trait for Type` (KEEL-028). W5: const parameters (`struct Buf<const N: usize>`, KEEL-125).

## GENERIC FUNCTIONS AND TYPES

<!-- test: check W4 -->
```keel
fn swap<T: Copy>(a: &mut T, b: &mut T)
    ensures *a == old(*b) && *b == old(*a)
{
    let t = *a
    *a = *b
    *b = t
}

fn max<T: Ord>(a: T, b: T) -> T
    ensures result >= a && result >= b && (result == a || result == b)
= if a >= b { a } else { b }

struct Pair<A, B> {
    first: A
    second: B
}

enum Maybe<T> { Just(T), Nothing }
```

Generic code is checked once and compiled once per concrete type (monomorphization). There is no run-time cost. Its proof is per concrete type too: a program that calls `max(3u8, x)` proves `max` for `u8`, as part of that program. So a generic that no code uses is not proved at all. `keel prove` says so after its count: "not proved: `max`, which is generic and used nowhere". A library proves its generics through its tests (keel-test(1)). The ownership rules (keel-ownership(7)) are checked for each concrete type as well. So an error in a generic body that only some types cause is reported at the body, with the instance it was found in: `in swap<Token>`.

### Const parameters

A **const parameter** is a length the generic is written for: `const N: usize` in its parameter list, beside or instead of type parameters. Inside the generic, `N` is a `usize` value in code and contracts, and it may be an array's length, in a type (`[u8; N]`) or a repeat (`[0; N]`):

<!-- test: run W5 -->
```keel
struct Buf<const N: usize> {
    data: [u8; N]
    len: usize
} invariant len <= N

impl<const N: usize> Buf<N> {
    fn new() -> Buf<N>
        ensures result.len == 0
    = Buf { data: [0; N], len: 0 }

    fn push(&mut self, b: u8)
        requires self.len < N
        ensures self.len == old(self.len) + 1
    {
        self.data[self.len] = b
        self.len += 1
    }

    fn is_full(&self) -> bool
        ensures result == (self.len == N)
    = self.len == N
}

fn first<const N: usize>(a: &[u32; N]) -> u32
    requires N > 0
= a[0]

fn main() {
    var small: Buf<2> = Buf.new()
    small.push(7)
    small.push(8)
    assert(small.is_full())
    var big: Buf<64> = Buf.new()
    big.push(1)
    assert(!big.is_full())
    assert(first(&[5u32, 6, 7]) == 5) // N = 3, from the argument
}
```

- **Its type is `usize`.** A const parameter of another type is `T0001`.
- **An array length** is an integer literal, a `const`, or a const parameter on its own. `[u8; N + 1]` is `T0001`.
- **A const argument** is an integer literal or a `usize` `const`, or, inside another generic, its const parameter: `Buf<64>`, `Buf<SIZE>`, `first::<3>(&a)`. Arguments go in the order the parameters are written. A type where a const parameter stands, or a const where a type parameter stands, is `T0001`.
- **Inference** works as for types. A length comes from an array argument (`first(&[5u32, 6, 7])`: `N = 3`), from what is expected (`let small: Buf<2> = Buf.new()`), and from a struct literal's array field. One that cannot be inferred is `T0001`, "a const argument of this call cannot be inferred".
- **Per value:** as with types, each instance is checked, compiled and proven for its value: `N` is that number in its proof. `Buf<2>` and `Buf<64>` above are two instances, and a message about one names it: "the invariant of `Buf<64>` may not hold when `push<64>` returns". So a contract that holds at one length and not another fails at that one. The same limits on instances apply.
- **Types compare by value:** `Buf<64>` is `Buf<SIZE>` when `SIZE` is 64. Inside the generic, `[u8; N]` is only `[u8; N]`.

## BOUNDS

What a generic body may do with a `T` depends on its bounds, each a trait written after a `:` and joined with `+` (`T: Ord + Copy`):

| Bound | Lets the body | Satisfied by |
|---|---|---|
| (none) | move, pass and return a `T`, and compare it in contracts | every type |
| `Eq` | also `==` and `!=` in compiled code, and `.eq` | a type with `impl Eq` (std has them for the integers and `bool`), what `==` compares without one (keel-types(7) ENUMS), and a parameter bound `Eq` or `Ord` |
| `Ord` | also `<`, `<=`, `>` and `>=`, and `.cmp` | a type with `impl Ord` (std has them for the integers), and a parameter bound `Ord` |
| `Copy` | also copy a `T`, including out of a reference (`let t = *a`) | every Copy type (keel-types(7) COPY AND MOVE), and a parameter bound `Copy` |
| `Int` | also arithmetic (`+ - * / %` and the wrapping `+% -% *%`), comparisons, `as` to and from integer types, `T.MIN` and `T.MAX`, and literals from 0 to 127 (they fit every integer type); a `T: Int` is also `Eq`, `Ord` and `Copy` | the machine integer types (`u8` .. `u64`, `i8` .. `i64`, `usize`, `isize`), and a parameter bound `Int` |
| any other trait | its methods | a type with an impl of it, and a parameter bound by it |

Each instance is checked and proven at its own type, so a `T: Int` body proves its arithmetic once per width it is used at (std.num(3)). In a contract a `T: Int` is an integer like any other, and any literal goes. A type argument must satisfy its parameter's bounds: `max(true, false)` is `T0001`, "`bool` is not `Ord`", at the call. A struct's or enum's type parameters may take bounds too (KEEL-095):

- **The invariant may use them.** In `struct HashMap<K: Hash, V>`, the struct's invariant may call `K`'s `hash` (std.map(3)), and so may its methods.
- **Every use of the type is checked.** A use is a type written, a struct literal, or a type an instance is made at, and each one must satisfy the bounds. `HashMap<[u8; 4], u8>` is `T0001`, "`[u8; 4]` is not `Hash`, which `HashMap`'s `K` needs", at each place that names it.
- **Inside a generic,** `HashMap<T, u8>` needs `T` to be bound by `Hash` itself.

## TYPE ARGUMENTS

A generic's type arguments are usually inferred: from the arguments (`max(3u8, x)`: `T = u8`), from a method's receiver (`p.first()`), from what is expected (`let p: Pair<u8, bool> = ...`), and from a struct literal's fields (`Pair { first: 1u8, second: true }`). When they cannot be, write them after `::`:

<!-- test: check W4 -->
```keel
enum Maybe<T> { Just(T), Nothing }

fn empty<T>() -> Maybe<T> = Nothing

fn two() {
    let m = empty::<u32>()
    let n: Maybe<u32> = empty() // or from what is expected
}
```

A call whose type arguments are neither written nor inferred is `T0001`: "a type argument of this call cannot be inferred". So is writing the wrong number of them. So is a generic that calls itself at an ever larger type (`f<T>` calling `f<Pair<T, T>>`), which would need an endless number of instances: the call that goes past 32 instances deep, or past type arguments of 256 parts, is `T0001`. A type argument is any type, references included: `Maybe<&mut u32>` follows the rules for values that hold references (keel-ownership(7) RULES).

## TRAITS

A trait is a small interface: methods, each a signature with its contract and no body, and **laws** that every implementation must satisfy. In a trait, `Self` is the type that implements it:

<!-- test: check W4 -->
```keel
trait Shape {
    fn area(&self) -> u32
        ensures result >= 1

    fn sides(&self) -> u8

    law has_sides(s: Self): s.sides() >= 3 || s.sides() == 0
}

struct Square {
    side: u16
}

impl Shape for Square {
    fn area(&self) -> u32 = (self.side as u32) * (self.side as u32) + 1

    fn sides(&self) -> u8 = 4
}
```

- **`impl Trait for Type`** gives each method of the trait once, with the trait's signature (`Self` read as `Type`). A method missing, extra or of another signature is `T0001`. Its contract is the trait's, so it writes none (`T0001`). Its body must establish the trait's `ensures`, given its `requires`, as any function must (V0002).
- **Each law is proven for each impl**, with `Self` the impl's type and the impl's methods: `T0020`, with a counterexample, if it does not hold. A method with an `=` body is transparent to the law (keel-functions(7)), so its body is what the law sees. A law may have a `by` block (keel-spec(7) LAWS).
- **Where an impl may be:** in the module of the trait or of the type, so that two modules cannot both implement one trait for one type. `str`'s module is std.str (KEEL-128). There is one impl per trait and type. An impl is of a type that is not generic: `impl<T> Shape for Poly<T>` is `T0001` until a later ticket.
- **Calling:** `s.area()` on a type with an impl, and on a `T: Shape` in generic code.
- **Not in this wave:** default method bodies, generic traits (`trait Into<T>`), associated types, and supertraits of your own: each is `T0001` or `P0002`.

Generic code may **rely** on its bounds' laws. In the proof of a generic function, every law of every bound is known for `T`, because each instance's `T` has an impl whose laws are proven. A sort proven for every `T: Ord` needs only `Ord`'s laws, whatever `cmp` does.

## OPERATORS AND EQUALITY

In compiled code, `==` and `!=` on a type with `impl Eq` call its `eq`, and `<`, `<=`, `>` and `>=` on a type with `impl Ord` call its `cmp` (`a < b` is `a.cmp(&b) == Less`). The integers and `bool` compare as the machine does, and two strs by their bytes, which their std impls agree with.

**In contracts, `==` is identity:** the same value, part for part, whatever `eq` says. So a type whose `eq` ignores case has values that are `==` in code and not in a contract. `Eq`'s laws only require `eq` to be an equivalence. `<` and the rest call `cmp` in contracts too.

## CORE TRAITS

std.core(3) declares them, in every program's prelude:

- **`Eq`** (`eq`; laws: reflexive, symmetric, transitive) and **`Ord`** (`cmp`; laws: antisymmetric, transitive, consistent with `eq`, and transitive for "at most", `transitive_le`). `Ord` needs `Eq`: `impl Ord for X` without `impl Eq for X` is `T0001`. std implements both for every integer type, and `Eq` for `bool` and, in std.str, for `str` (KEEL-128). These impls are proven in the programs that use them, as std's generic code is.
- **`Copy`** is structural (keel-types(7) COPY AND MOVE): a type is Copy when all its parts are, so `impl Copy` is `T0001`.
- **`Drop`** (`fn drop(&mut self)`): runs when an owned value is dropped (keel-ownership(7) DROP), for a struct or an enum, which is then not `Copy`. It is never called directly, and it is not a bound.
- **`Hash`** (`hash`, and `same`, with the law that `same` is `==`) is std.map(3)'s, for its keys. std implements it for every integer type and `bool`. **`Default`** comes with the collections that need it.

## SEE ALSO

[keel-types(7)](keel-types.7.md), [keel-spec(7)](keel-spec.7.md)
