---
title: keel-types(7)
section: manual
man: "7"
summary: Primitive types, arrays and slices, structs, enums, refinement types and spec-only types.
---

# keel-types(7)

## NAME

keel-types: Keel's types

**Available:** primitives W1, arrays and slices W2, structs/enums/refinements W3

## PRIMITIVES

| Type | Values |
|---|---|
| `i8 i16 i32 i64 isize` | signed integers |
| `u8 u16 u32 u64 usize` | unsigned integers |
| `bool` | `true`, `false` |
| `()` | unit, the value of statements |
| `never` | no value. Functions that never return (`panic`, kernel main loops) |
| `str` | UTF-8 text: `&[u8]` known to be valid UTF-8 |

Each integer type has `T.MIN` and `T.MAX`. There are **no implicit conversions**. Use `as`, which is proven to preserve the value (see [keel-arith(7)](keel-arith.7.md)).

## TYPE CHECKING

Signatures are written out in full, and types flow from them into the body. Nothing is inferred across functions.

- **Literals** take the type their place expects: `let x: u8 = 200`, or `f(1)` where `f` takes a `u64`. With nothing expected, an integer literal is an `i32`. A suffix fixes the type: `255u8`. A literal must fit its type, so `let x: u8 = 300` is `T0001`. `b'a'` is a `u8`, `"text"` a `str`, `true` and `false` are `bool`.
- **`let x = e`** gives `x` the type of `e`; `let x: T = e` checks `e` against `T`.
- **No implicit conversions.** `u8` and `u32` are different types, and mixing them is `T0001`. Convert with `as`, which works between integer types only (keel-arith(7)): `true as u8` is `T0001`.
- **Operators:**

| Operators | Operands | Result |
|---|---|---|
| `+ - * / % +% -% *% & \| ^` | two of the same integer type | that type |
| `<< >>` | an integer, shifted by any integer | the left operand's type |
| unary `-` | an integer | its type |
| `!` | `bool`, or an integer (bitwise not) | its type |
| `== !=` | two of the same type (in executable code: not a struct, and not an enum with a struct in its payloads; see ENUMS) | `bool` |
| `< <= > >=`, and chains like `a <= b < c` | the same integer type | `bool` |
| `&& \|\| ==> <==>` | `bool` | `bool` |

  A literal operand takes the other operand's type: `x + 1` and `1 + x` both have `x`'s type. The same holds for anything whose value is made only of literals, like `(1 + 2)`, `{ 0 }` or `if c { 0 } else { 1 }`.
- **`if`**: the condition is a `bool`. With `else`, both branches have the same type, and a branch made only of literals takes the other's: `if c { 0 } else { n }` has `n`'s type. Without `else`, the `if` is `()`.
- **Blocks** have the type of their last expression, or `()` if they end with a statement, or `never` if they end with `return`.
- **`never`** (the type of `return`, `panic(...)` and `unreachable()`) fits wherever any type is expected.
- **Calls** pass exactly as many arguments as the function has parameters (`T0002`), each checked against its parameter. Calling something that is not a function is `T0003`.
- **Assignment** is only to a `var`. Assigning to a `let` or a parameter is `T0006`.
- **`T.MIN` and `T.MAX`** are values of the integer type `T`.
- **In contracts, laws, spec functions and ghost code** integers are mathematical (keel-arith(7)): integers of any types mix, and arithmetic on them gives an `int`. So `ensures result == n * (n + 1) / 2` compares a `u64` with an `int`, and that is fine.

Names brought in by `use` are type-checked once modules are (multi-module, KEEL-025); until then, what they refer to is taken on trust.

## ARRAYS AND SLICES

```keel
let a: [u32; 4] = [1, 2, 3, 4]      // fixed size, value type
let z = [0u8; 4096]                 // repeated element
let s: &[u32] = &a                  // slice: borrowed view, length known at run time
let t = s[1..3]                     // sub-slice
a.len, s.len                        // usize
```

Indexing `a[i]` requires a proof that `i < a.len` (`V0004`).

Their typing rules:

- **`[T; n]`** has a fixed length `n`, written as an integer literal, a `const`, or a generic's const parameter (keel-generics(7) Const parameters). `[1, 2, 3]` is a `[i32; 3]` (its elements' type, which an expected type can set), `[0u8; 4096]` a `[u8; 4096]`, and `[]` needs an expected type to know its element type.
- **`a[i]`** takes a `usize` index and gives an element. `a[lo..hi]` gives a slice `[T]`. Indexing works through a reference: `s[i]` for `s: &[u32]`. A `str` indexes as its bytes: `s[i]` is a `u8` and `s.len` counts bytes. `s[lo..hi]` is a `str`, and `lo` and `hi` must be proven character boundaries (V0016, std.str(3)).
- **`a.len`** is a `usize`, for arrays, slices and references to them.
- **`&x`** is a `&T` and **`&mut x`** a `&mut T`; **`*r`** is what `r` points at. A reference to a reference is written `& &T` (`&&` is always the logical operator, [keel-syntax(7)](keel-syntax.7.md)). Where a `&[T]` is expected a `&[T; n]` may be given, and where a `&T` is expected a `&mut T` may be; nothing else converts.
- **`a..b` and `a..=b`** are ranges of their operands' integer type. A `for` loop runs over one, and its variable has that type, as does a quantifier's (`forall i in 0..n: ...`). Messages call a range's type `Range<T>`; it is not a type you can write.

## STRUCTS

<!-- test: check W3 -->
```keel
pub struct Point {
    pub x: i32
    pub y: i32
}

pub struct Range {
    lo: u32
    hi: u32
} invariant lo <= hi

pub fn origin() -> Point = Point { x: 0, y: 0 }
```

An `invariant` must hold whenever a value is built, passed, returned or borrowed. Inside methods taking `&mut self` it may be broken temporarily, but it must be restored before returning (`V0012`). keel-contracts(7) VERIFICATION lists exactly where it is proven and where assumed.

Fields are private to the module unless marked `pub`. A struct with private fields can only be built inside its module, which is how invariants stay trustworthy.

Their typing rules:

- **A struct literal** `Point { x: 1, y: 2 }` gives every field exactly once, in any order. Each value is checked against its field's type, so literals take it (`head: 0` is a `usize` in `Ring`). An unknown field, a field given twice and a field left out are each `T0004`.
- **`p.x`** is the field's type. It works through references: `r.x` for `r: &Point` or `&mut Point`, as for `.len`. A name that is neither a field nor a method is `T0004`, with a did-you-mean.
- **Assigning a field** (`p.x = 3`, `self.len += 1`) needs a place that may change: a field of a `var`, or of something reached through `&mut`. Anything else is `T0006`.
- **Inside the invariant** the fields are in scope by bare name (`lo <= hi`) and as `self.lo`. Integers there are mathematical, as in contracts.
- **Methods** are functions in an `impl` block for the struct, called as `p.m(args)`, or `Point.f(args)` for one with no `self` (keel-functions(7) METHODS).
- **Generic structs** (`struct Pair<A, B>`) take type arguments like `Option<T>`: `Pair<u8, bool>` (keel-generics(7)).

## ENUMS

<!-- test: check W3 -->
```keel
pub enum Shape { Circle(u16), Rect(u32, u32), Empty }

fn area(s: Shape) -> u64 = match s {
    Circle(r) => 3 * r as u64 * r as u64
    Rect(w, h) => w as u64 * h as u64
    Empty => 0
}
```

When the expected type is an enum, its variants may be written without the enum name (`Circle` instead of `Shape.Circle`). Matches must be exhaustive (`T0005`). Payload-free enums support `==` automatically.

`Option<T>` (`Some(v)`, `None`) and `Result<T, E>` (`Ok(v)`, `Err(e)`) are in the prelude, with `Ordering` (`Less`, `Equal`, `Greater`).

Their typing rules:

- **A variant with a payload** is a constructor: `Shape.Rect(2, 3)` checks each argument against its payload type, and passing too many or too few is `T0002`. A variant without one, `Shape.Empty`, is a value of the enum.
- **A bare variant** (`Circle(r)`, `Empty`) needs an expected type that is an enum with a variant of that name. With none, or one without the variant, it is `N0001`.
- **Generic enums:** `Option` and `Result` are in the prelude, and your own are declared like them, `enum Maybe<T> { Just(T), Nothing }` (keel-generics(7)). Their type arguments come from what is expected or from the payload: `Some(7u8)` is an `Option<u8>`, and `let x: Option<u32> = Some(7)` makes the `7` a `u32`. `None` and `Err(e)` with nothing to say the rest are `T0001`: write the type, `let x: Option<u32> = None`.
- **`==` and `!=`** work on any enum in contracts, spec functions and ghost code. In executable code, on an enum whose payloads can themselves be compared there: integers, `bool`, `()`, other such enums (so `Option<u32>` and `Shape`), but not structs, arrays or slices.
- **Methods** go in an `impl` block for the enum, as for structs.

`match` is described in keel-control(7) MATCH.

## REFINEMENT TYPES

<!-- test: check W3 -->
```keel
type Port = u16 where self >= 1024

type Even = u32 where self % 2 == 0

type Index = usize where self < 64
```

A refinement is its base type plus a predicate. Values flowing **into** a refinement type must be proven to satisfy it. Values read **from** one can be assumed to satisfy it. Refinements are free at run time.

Their typing rules:

- **For type checking a refinement is its base type.** `Port` has `u16`'s operations, and a `u16` and a `Port` mix freely: `p + 1` is a `u16`, and a `u16` is accepted where a `Port` is expected. Whether the predicate holds is the prover's question, not the type checker's.
- **`self` in the `where`** is a value of the base type, and integers there are mathematical.
- **An alias without `where`** (`type Count = u64`) is just another name for its type.
- **Proving:** what flows in is proven (V0012) and what flows out is assumed, at the places keel-contracts(7) VERIFICATION lists. A refinement nested inside another type (`[Port; 4]`, `Option<Port>`, `&[Port]`) is V0011 until W4.

## REFERENCES AND POINTERS

`&T` and `&mut T`: see [keel-ownership(7)](keel-ownership.7.md). `*T` and `*mut T`: raw pointers, only in trusted code. See [keel-trusted(7)](keel-trusted.7.md).

## SPEC-ONLY TYPES

Usable only in contracts, spec functions, laws and ghost code:

| Type | Meaning |
|---|---|
| `int` | mathematical integer (unbounded) |
| `nat` | `int` that is ≥ 0 |
| `seq<T>` | mathematical sequence |
| `set<T>` | mathematical set |
| `map<K, V>` | mathematical finite map |

Their operations (`s.len`, `s[i]`, `s[a..b]`, `s + t`, `s.push(v)`, `seq.of(a)`, `set.empty()`, `m[k]`, ...) and their equality (the same elements) are in [std.spec(3)](std.spec.3.md). In specs a `seq<u8>` is a `seq<int>`, as a `u8` is an `int`.

## COPY AND MOVE

A type is **`Copy`** when every part of it is: integers, `bool`, `()`, shared references `&T` (and `&[T]`, `str`), arrays of `Copy` elements, and structs and enums whose fields and payloads are all `Copy` (`Option<u32>` is, `Option<&mut u32>` is not). A `Copy` value is copied where it is used; any other value moves. `&mut T` is never `Copy`, nor is a type with an `impl Drop` or that owns memory (`Box`, `Vec`, from W4), nor anything containing one: copying it would drop it twice (keel-ownership(7) DROP). So `[x; n]`, which copies `x`, needs `x`'s type to be `Copy`. No annotation is needed or possible. See [keel-ownership(7)](keel-ownership.7.md) MOVES.

## DIAGNOSTICS

`T0001` type mismatch, `T0002` wrong number of arguments, `T0004` unknown field or method (and fields left out of or repeated in a struct literal), `T0005` non-exhaustive match, `T0006` assignment to immutable binding, `T0012` spec-only type in exec code.

## SEE ALSO

[keel-arith(7)](keel-arith.7.md), [keel-generics(7)](keel-generics.7.md), [keel-layout(7)](keel-layout.7.md)
