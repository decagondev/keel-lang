---
title: keel-trusted(7)
section: manual
man: "7"
summary: The trust boundary covering trusted functions and blocks, raw pointers, assume, extern C and inline asm.
---

# keel-trusted(7)

## NAME

keel-trusted: code that is believed rather than proven

**Available:** W5: trusted functions and blocks, `assume`, raw pointers (KEEL-080), `extern "C"` and `@export` (KEEL-081), and inline assembly (KEEL-082).

## DESCRIPTION

Some code cannot be proven by Keel: device registers, assembly, foreign C, memory reached through an address. `trusted` marks that code. Its **body is not verified** and its **contract is assumed**. Everything that calls it is still verified against the contract.

Trusted code is still Keel. It is type-checked, and ownership- and borrow-checked like any other code (keel-ownership(7)): a value moves once, a borrow ends before a conflicting one, and every value is dropped once. Only the proof is skipped: no obligation is generated for it, so V0001 to V0015 are never reported inside it.

**Rule of thumb:** a trusted function should be under ten lines, do one hardware or FFI thing, and have a contract a reviewer can check by eye. keel-audit(1) lists all trusted code.

## TRUSTED FUNCTIONS

<!-- test: check W5 -->
```keel
trusted fn clamp_index(i: usize, n: usize) -> usize
    requires n > 0
    ensures result < n
{
    if i < n { i } else { n - 1 }
}
```

The body is compiled but not proven: nothing checks that `result < n`. A caller assumes the `ensures` wherever the `requires` held, and its own `requires` are still proven at every call. A trusted function has a body; only std's own may leave it out, for the compiler to write (std.vec(3), std.slice(3) `swap`).

If the contract is false, verified code that relies on it can go wrong. `keel build --paranoid` keeps its run-time checks of overflow, bounds and the rest everywhere, trusted code and its callers included, so a false contract that leads to one of those stops the program (keel-build(1) PARANOID).

## TRUSTED BLOCKS

<!-- test: check W5 -->
```keel
fn first_byte(p: *u8, n: usize) -> u8
    requires n > 0
{
    var b: u8 = 0
    trusted {
        b = *p
        assume b < 128
    }
    b
}
```

`trusted { ... }` inside a verified function is a statement whose body is not verified. After it, the prover knows:

- **what the block may have written is unknown:** each variable it assigns, and each place it writes through a reference, gets a new, unconstrained value of its type;
- **then each `assume P` in the block holds**, of the values after the block: so `b = *p` then `assume b < 128` says what `b` is from then on.

Nothing else from the block reaches the proof: not its arithmetic, its branches or the contracts of what it calls. A block's own `let`s end with it, as in any block.

### What a pointer may write

A raw pointer borrows nothing, so it may outlive the `&mut x` it was made from, and `x` may be assigned again while it does. The prover therefore counts as **exposed** each local whose `&mut` the function takes anywhere (`&mut x`, `&mut x.f`, `&mut a[i]`, and a method's `&mut self`), and what each `&mut` parameter points at. After each trusted block, and after each call of a function that may run trusted code (a trusted fn with a body, a function with a trusted block, or one that calls either), every exposed local gets a new, unconstrained value of its type, before the call's `ensures` or the block's `assume`s are believed:

<!-- test: check W5 -->
```keel
trusted fn addr(x: &mut u8) -> *mut u8 = x as *mut u8

trusted fn poke(p: *mut u8) {
    *p = 7
}

fn stale() -> u8 {
    var x: u8 = 1
    let p = addr(&mut x)
    x = 1
    poke(p) // x is unknown from here: `poke` may have written it through p
    x
}
```

A local whose `&mut` is never taken keeps its value and its facts across trusted code, and std's own trusted functions (std.vec(3), std.box(3), std.slice(3) `swap`) write only what their contracts say. Anything else a pointer reaches, memory Keel has no name for, is what the trusted code's contract and its reviewer vouch for.

## ASSUME

`assume P` tells the prover to believe `P`. `P` is a contract expression (keel-contracts(7)): mathematical integers, quantifiers and `old` are allowed. It is allowed only in trusted code, a trusted function or a trusted block (T0011 elsewhere). In a trusted function it is a note for the reader, since nothing there is proven; in a block it is the block's only contract.

## RAW POINTERS

`*T` points at a `T` it does not own; `*mut T` may also write it. A raw pointer is a plain value: it is Copy, it compares with `==` and `!=`, and it carries no borrow, so the ownership checker never ties it to what it points at. Verified code may hold, pass, store and compare pointers. The operations are trusted code's only (T0011 elsewhere):

| Operation | Meaning |
|---|---|
| `&x as *T`, `&mut x as *mut T` | the address of a place (a pointer to an element: `&a[i] as *T`) |
| `p as *T` | a `*mut T` as a `*T` (only that way round) |
| `p as usize`, `n as *T`, `n as *mut T` | a pointer as its address, and an address as a pointer |
| `*p` | the `T` at `p`, read; and `*p = v` for a `*mut T`, written. `T` must be Copy |
| `p.add(n)` | the pointer `n` elements of `T` further on (`n: usize`) |
| `slice_from_raw(p, n)` | `&[T]` of the `n` elements at `p`; `slice_from_raw_mut(p, n)` for a `*mut T`, `&mut [T]` |

Nothing is checked about a pointer: that it is aligned, points into memory that is yours, or is not null. That is what the contract of the trusted code around it says, and what a reviewer checks. A slice made from a pointer borrows nothing Keel knows of, so it is kept no longer than the trusted code that made it needs.

In proofs a pointer is an opaque value: two are equal or not, and nothing else is known of them.

## EXTERN C

An `extern "C" fn` declares a function written in C. It has a signature and a contract but no body, and its name is the C symbol it calls:

<!-- test: run W5 -->
```keel
extern "C" fn write(fd: i32, buf: *u8, n: usize) -> isize
    ensures result <= n as isize

fn main() {
    let msg: [u8; 3] = [104, 105, 10] // "hi\n"
    var sent: isize = 0
    trusted {
        sent = write(1, &msg[0] as *u8, msg.len)
    }
}
```

An extern is a trusted fn whose body is C (TRUSTED FUNCTIONS):

- **Calls:** any exec code may call it. Its `requires` are proven at each call, and its `ensures` are assumed after it.
- **Writes:** it may write through any pointer it is given or has kept, so its calls count as trusted code that may write (What a pointer may write).
- **What it cannot have** (each `T0001`):
  - a body;
  - an ABI other than `"C"`;
  - type parameters or `decreases`;
  - a signature type outside the ABI below.
- **No variadics:** a `...` among its parameters is `P0002`. A function such as `printf` needs a fixed-arity wrapper written in C, declared as an extern.
- **Names:** the same C symbol may be declared by more than one extern, and by an extern and an `@export`. Keel binds each extern to its symbol by name only, so a C header's own prototype of `write` never meets Keel's.

### Exporting to C

`@export("name")` makes a function callable from C as the symbol `name`:

<!-- test: check W5 -->
```keel
@export("percent_of")
fn percent_of(part: u32, whole: u32) -> u32
    requires whole > 0
    requires part <= whole
    ensures result <= 100
= ((part as u64) * 100 / (whole as u64)) as u32
```

- **What it marks:** an exec function, verified or trusted, that is not generic and not a method, with an ABI signature.
- **The name:**
  - is a C identifier, not a C keyword and not `main`;
  - does not start with `_` or `keel_`;
  - is used by no other `@export`.
  - Keel cannot know every symbol a C library defines. A name such as `write` or `malloc` meets libc's at link time, and Keel's own runtime uses libc, so choose a name your program owns.
- **Its contract:**
  - **`ensures`** are proven as for any function, so C may rely on them.
  - **`requires`:** Keel calls it as it calls any function, with its `requires` proven. Nothing proves them for C, so the symbol `name` checks each one at run time, in every build mode, before the body runs. A C caller that breaks one stops the program with `panic: requires of percent_of broken by its C caller` and exit status 101.
  - **The check must be able to run:** each such `requires` is built from parameters, constants, fields and `.len`, compared with `==`, `!=`, `<`, `<=`, `>` or `>=` and joined with `&&`, `||` and `!`. Arithmetic, calls and quantifiers are `T0001`.

### The C ABI

| Keel | C |
|---|---|
| `i8` `i16` `i32` `i64` `isize` | `int8_t` `int16_t` `int32_t` `int64_t` `int64_t` |
| `u8` `u16` `u32` `u64` `usize` | `uint8_t` `uint16_t` `uint32_t` `uint64_t` `uint64_t` |
| `bool` | `bool` |
| `*T`, `*mut T`, with `T` any type on this list | `T*` |
| a `@repr(C)` struct or enum (keel-layout(7)), by value | the C struct or enum of the same layout |
| `()` as a result | `void` |

References, slices, arrays, strings, and structs and enums without `@repr(C)` are `T0001` in an extern or exported signature, with a hint to pass a raw pointer. A reference handed to C could be kept past its borrow, and Keel's own layouts are not C's. An asm operand is a scalar: an integer, a `bool` or a raw pointer, never a struct.

## INLINE ASSEMBLY

`asm(template, operands...)` runs machine instructions. It is trusted-only (`T0011` elsewhere), and it is an expression of type `()`:

<!-- test: check W5 -->
```keel
trusted fn outb(port: u16, v: u8) {
    asm("outb %al, %dx", in("al") v, in("dx") port)
}

trusted fn enable_interrupts() {
    asm("sti")
}

trusted fn halt_forever() {
    while true {
        asm("cli")
        asm("hlt")
    }
}

trusted fn add(a: u64, b: u64) -> u64 {
    var x = a
    asm("addq {1}, {0}", inout(reg) x, in(reg) b, clobber("cc"))
    x
}
```

### The template

The template is a string in the assembler syntax the C compiler takes: AT&T on x86_64, and the standard syntax on riscv64. Keel passes it through after one change:

- **Operands:** `{0}`, `{1}` and so on are the operands, numbered in the order they are written, with clobbers not counted. `{}` is the next one after the last.
- **Braces:** `{{` and `}}` are a literal brace.
- **Everything else** reaches the assembler as written, `%` included: `%al` is the register `%al`.

### Operands

| Operand | Meaning |
|---|---|
| `in(reg) e` | `e`'s value, in a register the compiler chooses |
| `in("dx") e` | `e`'s value, in the register `dx` |
| `out(reg) p`, `out("a0") p` | the instruction's result, written to the place `p` afterwards |
| `inout(reg) p`, `inout("a0") p` | `p`'s value in, and the result written back to `p` |
| `clobber("cc")`, `clobber("memory")` | the instruction changes the flags, or memory, or the register named |

- **Operand types:** each operand is an integer, a `bool` or a raw pointer, and `T0001` otherwise.
- **Places:** an `out` or `inout` operand is a place that may be written: a `var`, its fields and elements, or a `*mut T` dereference (`T0006` otherwise).
- **Register names:** a named register is an identifier, `"al"` or `"a0"`. One register may be named once in an asm, and a named register may not also be clobbered (`T0001`).
- **What the compiler may do:** an asm is never removed, duplicated, or moved across another asm.
  - **The compiler's view of memory:** it assumes memory is unchanged unless `clobber("memory")` says otherwise. An asm that writes memory, or that must stay in order with ordinary loads and stores (a fence, an MMIO barrier), says so.
  - **The prover's view of memory:** Keel's proofs assume nothing either way. After an asm, its `out` and `inout` places are unknown, and the enclosing trusted block's rule covers the rest.

### Examples

<!-- test: check W5 -->
```keel
// riscv64: wait for an interrupt, and read the cycle counter
trusted fn wfi() {
    asm("wfi")
}

trusted fn cycles() -> u64 {
    var c: u64 = 0
    asm("rdcycle {0}", out(reg) c)
    c
}
```

The x86_64 functions above use `cli`, `sti` and `hlt`, which only kernel code may run. They compile into freestanding code today: keel-build(1) `--emit c`, then `cc -ffreestanding -c`. A bootable image comes with `--target freestanding-x86_64` (KEEL-084). The template is not checked against an architecture: an x86_64 instruction in a riscv64 build is the assembler's error.

## DIAGNOSTICS

`T0011` a trusted-only construct (a raw pointer operation, `slice_from_raw`, `assume`, `asm`) outside trusted code. `T0001` a `trusted fn` without a body outside std, or a `trusted struct` outside std; an extern or `@export` that breaks a rule of EXTERN C (a body, its ABI, its signature types, type parameters, `decreases`, the export's name, or a `requires` the export cannot check at run time); or an attribute Keel does not know, or knows from keel-layout(7) but does not implement yet; an asm whose template or operands break a rule of INLINE ASSEMBLY (a placeholder with no operand, an unclosed brace, an operand type outside the C ABI, a register named twice or both used and clobbered, a register or clobber that is not an identifier). `T0006` an `out` or `inout` operand that cannot be written. `P0002` a `...` in an extern's parameters, or an asm operand that is not `in`, `out`, `inout` or `clobber`.

## SEE ALSO

[keel-audit(1)](keel-audit.1.md), [keel-layout(7)](keel-layout.7.md), [std.mmio(3)](std.mmio.3.md), [keel-ownership(7)](keel-ownership.7.md), [keel-build(1)](keel-build.1.md)
