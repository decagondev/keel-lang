---
title: keel-layout(7)
section: manual
man: "7"
summary: Attributes that control memory layout, linkage and placement.
---

# keel-layout(7)

## NAME

keel-layout: controlling layout and linkage with attributes

**Available:** W5 (KEEL-081, KEEL-083, KEEL-084): `@export`, `@repr(C)`, `@packed`, `@align(N)`, `@section(".name")`, `@naked` and `@panic_handler`; `@bitvector` (KEEL-088, keel-proving(7)); and the built-ins `size_of` and `align_of`. Attributes are parsed on every item. Each one the table lists that a later ticket implements is `T0001` (not available yet), and an attribute the table does not list is `T0001` (unknown attribute).

## ATTRIBUTES

| Attribute | Applies to | Effect | Available |
|---|---|---|---|
| `@repr(C)` | struct, fieldless enum | C's layout, and allowed across the C ABI | W5 |
| `@packed` | `@repr(C)` struct | No padding: every field at alignment 1 | W5 |
| `@align(N)` | struct, const | Minimum alignment `N`, a power of two from 1 to 4096 | W5 |
| `@export("name")` | fn | Callable from C as the symbol `name`, its `requires` checked at run time (keel-trusted(7)) | W5 |
| `@section(".name")` | fn, const | Placed in the linker section `.name` | W5 |
| `@naked` | trusted fn | No prologue or epilogue | W5 |
| `@copy` | struct, enum | Type is copied, not moved (all fields must be `Copy`) | later |
| `@inline`, `@noinline` | fn | Inlining hints | later |
| `@panic_handler` | fn | Called on panic in freestanding programs | W5 |
| `@may_diverge` | fn | Exempt from the termination proof | later |
| `@bitvector` | fn, lemma | Exact bit-level proofs (keel-proving(7) BIT-VECTOR PROOFS) | W5 |
| `@timeout(ms)` | fn | Per-function proof timeout | later |

An item takes each attribute at most once (`T0001`).

## @repr(C)

<!-- test: check W5 -->
```keel
@repr(C)
struct GdtEntry {
    limit: u16
    base_lo: u16
    base_mid: u8
    access: u8
    flags: u8
    base_hi: u8
}

@repr(C)
enum Color { Red, Green, Blue }

const _ = assert(size_of::<GdtEntry>() == 8)

const _ = assert(size_of::<Color>() == 4)
```

A `@repr(C)` struct is laid out as C lays out the same struct on the target: fields in written order, each at the next offset that is a multiple of its alignment, and the size rounded up to the struct's alignment, the largest of its fields'.

Its fields are of **C-layout types**:
- integers, `bool`, and raw pointers `*T` and `*mut T` (to any `T`);
- arrays `[T; N]` of C-layout types with `N` > 0;
- other `@repr(C)` structs and enums;
- std.mmio(3)'s device registers `Reg<T>`, laid out as their `T`.

A reference, a slice, `str`, a `Vec`, `()`, or a struct or enum without `@repr(C)` is `T0001`. So is a generic `@repr(C)` struct, or one with no fields (C has no empty structs).

A `@repr(C)` enum has no payloads (`T0001` otherwise): it is a C enum, 4 bytes at alignment 4, its variants numbered 0, 1, 2 in written order.

`@repr(C)` structs and enums may cross the C ABI (keel-trusted(7) THE C ABI): by value and as `*S` or `*mut S`, in extern and `@export` signatures. Asm operands stay scalars.

| Type | Size | Alignment |
|---|---|---|
| `i8`, `u8`, `bool` | 1 | 1 |
| `i16`, `u16` | 2 | 2 |
| `i32`, `u32`, a `@repr(C)` enum | 4 | 4 |
| `i64`, `u64`, `isize`, `usize`, `*T`, `*mut T` | 8 | 8 |
| `[T; N]` | `N` × size of `T` | alignment of `T` |

These are the sizes on x86_64 and riscv64, the targets Keel builds for. Every build checks Keel's layout of each `@repr(C)` type against the C compiler's: the generated C asserts both numbers (`_Static_assert`), so a difference stops the build.

## @packed and @align(N)

<!-- test: check W5 -->
```keel
@repr(C)
@packed
struct Header {
    magic: u32
    kind: u8
    len: u16
}

@repr(C)
@align(64)
struct Line {
    data: [u8; 48]
}

const _ = assert(size_of::<Header>() == 7)

const _ = assert(align_of::<Line>() == 64)

const _ = assert(size_of::<Line>() == 64)
```

- **`@packed`** puts every field at alignment 1: no padding, and the struct's alignment is 1. It needs `@repr(C)`, cannot be combined with `@align`, and cannot contain an `@align` type, even inside a field or an array (`T0001`): packing it would break that type's alignment. A field of a packed struct may be unaligned, so it is read and written by value only: a reference to it (`&h.len`, `&mut h.len`) is `T0001`.
- **`@align(N)`** raises a struct's alignment to at least `N`, and its size rounds up to a multiple of it.
  - On a `const`, it places the const's value in memory at that alignment.
  - `N` is a power of two from 1 to 4096 (`T0001`).

## @section(".name")

<!-- test: check W5 -->
```keel
@section(".multiboot")
@align(4)
const MULTIBOOT: [u32; 3] = [0x1BADB002, 0, 0xE4524FFE]
```

- **On a fn:** puts its code in the linker section `.name`.
- **On a const:** puts its value there, kept in the binary even if no code reads it. The const must have a C-layout type.
- **Uses of a const:** Keel code still sees its value, as for every const.
- **The name** starts with `.` and has letters, digits, `.`, `_` and `$` only (`T0001`). Which sections exist is the linker script's business (KEEL-084).

## @panic_handler

<!-- test: check W5 -->
```keel
@panic_handler
fn on_panic(msg: str, at: str) {}
```

In a freestanding program (keel-build(1) TARGETS), each panic calls this function with its message and its source position, or an empty `at` when there is none. Panics come from `panic`, a failed `--paranoid` check, or an `unreachable` reached; only a failed check has a position: the file as keel names it, then line and column (`src/main.kl:12:5`).
- **When it returns,** the runtime halts by spinning forever. A handler usually writes the message to a UART and halts the machine itself.
- **What it is:** an exec fn taking `(str, str)` and returning `()`, not generic and not a method, and at most one in a program (`T0001`).
- **In a native program** it is not called: a panic prints `panic: <msg>` and exits with status 101 there.
- **A panic inside the handler** calls nothing again: the runtime halts at once.

## @naked

<!-- test: check W5 -->
```keel
@naked
trusted fn spin() {
    asm("1: pause")
    asm("jmp 1b")
}
```

A naked function has no prologue or epilogue: the C compiler emits nothing but its asm, so the asm must read its arguments from where the ABI puts them, and return itself.
- **What it is:** a `trusted fn` returning `()`.
- **Its body:** asm with no operands, and nothing else (`T0001`).
- **Its templates** reach the assembler exactly as written: there are no operands, so there are no placeholders, and `{` and `%` are not special.

## STATIC CHECKS

`size_of::<T>()` and `align_of::<T>()` are a C-layout type's size and alignment, as `usize` constants. Code and contracts may use them, and they are `T0001` on any other type: Keel's own layout of other types is not a promise.

In a generic function they may ask of a type parameter. Each instance asks of its own type argument, so an instance at a type with no C layout is `T0001`, reported at the call that makes it (std.mmio(3) `at` relies on this).

`const _ = assert(cond)` checks `cond` when the program is compiled.
- **The condition** is a `bool` computed from literals, consts, `size_of` and `align_of`, with arithmetic, comparisons and `&&`, `||`, `!`.
- **When it is false,** the build stops with `T0013`, naming both sides of a false comparison.
- **The name:** a `const _` holds nothing and may appear any number of times; it must be an `assert`.

## DIAGNOSTICS

- **`T0001`:**
  - an attribute on an item it does not apply to, or given twice;
  - a `@repr(C)` type that breaks a rule of @repr(C), or a `@packed` or `@align` that breaks theirs (a packed struct containing an `@align` type included);
  - a reference to a packed field;
  - a bad section name;
  - a `@naked` function that is not trusted, returns a value, or has anything but operand-free asm in its body;
  - a `@panic_handler` with the wrong signature, or a second one;
  - `size_of` or `align_of` of a type without a C layout, or a generic instance that asks it of one;
  - a `const _` that is not an `assert`, or whose condition cannot be computed at compile time.
- **`T0013`:** a static assertion that is false.

## SEE ALSO

[keel-trusted(7)](keel-trusted.7.md), [keel-types(7)](keel-types.7.md)
