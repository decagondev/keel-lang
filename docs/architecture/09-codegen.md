---
title: Erasure and Code Generation
section: architecture
summary: Removing proof-only code, then emitting readable C11 and invoking the C compiler.
---

# Erasure and Code Generation

## 1. Ghost erasure

After every obligation is proven, the eraser deletes everything that is not `exec`:

```mermaid
flowchart LR
    H["HIR (exec + ghost + spec)"] --> E["Eraser"]
    E -->|"drop"| X["contracts, laws, spec fn, lemmas, ghost let, assert, lemma calls, reveal"]
    E -->|"keep"| K["exec HIR"]
    K --> V["HIR validator: no ghost/spec nodes remain"]
    V --> C["C backend"]
```

Erasure is sound because the type checker already guarantees that no exec value depends on a ghost or spec value (see [Type Checker](05-type-checker.md) §3). `assert` is erased because it has been **proven**. It is not a run-time check.

`--paranoid` mode is the exception, for defence in depth. In this mode the backend keeps overflow, bounds and `assert` checks as run-time traps. It is meant for running alongside the proofs when getting started, or when auditing a new compiler version.

## 2. Backend interface

```mermaid
classDiagram
    class IBackend {
        <<interface>>
        +emit(ExecCrate, BackendOptions) Result~Artifacts~
    }
    class CBackend {
        C11 text, wave 1
    }
    class LlvmBackend {
        LLVM IR, post wave 7
    }
    IBackend <|.. CBackend
    IBackend <|.. LlvmBackend
```

## 3. C mapping

| Keel | C11 |
|---|---|
| module `ring` | `ring.c` + `ring.h` |
| `fn push` in `ring` | `keel_ring_push` (the `@export("name")` attribute overrides it) |
| `u32` | `uint32_t` |
| `bool` | `bool` (`<stdbool.h>`) |
| `struct Ring` | `typedef struct keel_ring_Ring {...} keel_ring_Ring;` |
| `enum Option<u32>` | tagged struct `{ uint8_t tag; union { uint32_t some; } as; }`, monomorphized |
| `[u32; 64]` | struct wrapper `{ uint32_t v[64]; }`, so arrays are passed by value |
| `&[T]` | `{ const T* ptr; size_t len; }` |
| `&mut T` | `T*` (proven non-aliasing, so the backend emits `restrict`) |
| `a + b` (proven) | `a + b` (no check needed: it was proven not to overflow) |
| `a +% b` | Unsigned: `a + b`. Signed: performed in unsigned, then converted back. |
| `match` | `switch` on the tag |
| `for` / `while` | `while` |
| `trusted asm` | `__asm__ volatile` |

**Rule: the emitted C must not contain undefined behaviour.** Every place where C has UB (signed overflow, out-of-range shifts, out-of-bounds access, null dereference) is either proven absent by a `V` obligation, or avoided by construction (wrapping ops go through unsigned types). This mapping table is part of the trusted base and is reviewed with care.

## 4. Readable output

Generated C is meant to be read:

- Keel source lines are kept as `#line` directives, so the C debugger shows `.kl` lines.
- Names stay recognizable. Temporaries are named after their source expression (`tmp_mid`).
- The C output for the compiler itself becomes the **bootstrap seed** later (see [Bootstrap](13-bootstrap.md)).

## 5. Invoking the C compiler

```mermaid
sequenceDiagram
    participant D as Driver
    participant B as CBackend
    participant C as cc
    D->>B: emit(crate)
    B-->>D: build/c/*.c, *.h
    D->>C: $CC -std=c11 -O2 -fno-strict-aliasing -ffreestanding? -I rt/ build/c/*.c rt/keel_rt.c -o app
    C-->>D: exit code, stderr
    D-->>D: on failure, report C0001 with stderr (this is always a Keel bug)
```

- `$CC` comes from `keel.toml` `[build] cc`, then the `CC` environment variable, then `cc`.
- A C compiler error on generated code is **always a Keel bug** (`C0001` says so and asks for a report).
- Freestanding targets add `-ffreestanding` and their target's flags, and compile with `rt/keel_rt_free.c` in place of `keel_rt.c`: to one object, or with a linker script to an ELF (`-nostdlib -static`). Section 21 has what was built.

## 6. Laws and tests

- **Differential testing** (CG-002, KEEL-058): each program in `tests/run/` runs through `tests/run/run_matrix.sh`, and every build must print the expected output.
  - The builds: `keel run` and `keel run --release` themselves, then keel's emitted C (`keel build --emit c`) with gcc and clang at `-O0`, `-O1` and `-O2`.
  - All use `-std=c11 -Wall -Wextra -Werror -pedantic`. A program that exits non-zero or writes to stderr fails too.
  - `tests/run/unproven/` takes its C from `cgendump` instead, unproven: codegen tested ahead of the prover.
- **UB sanitizer pass** (CG-001): the same C, with gcc and clang, at `-O0` and `-O2`, under `-fsanitize=address,undefined -fno-sanitize-recover=all`. Any sanitizer report is a soundness bug.
- **The harness is tested too.** `Inputs/bad_c.sh` stands in for keel's C with one defect each: a signed overflow, a heap read out of bounds, output that depends on the optimization level or on the compiler, a quiet non-zero exit, a warning. Each one must stop the matrix.
- **The lane:** `tools/ci/lane.sh codegen <preset>` runs label `run` in every CI build job. It sets `KEEL_CI=1`, which turns a missing gcc or clang into a failure instead of a skip.
- **Erasure**: the exec HIR contains no ghost or spec nodes. This is the validator from §1.

## 7. As built (KEEL-052, KEEL-053, KEEL-054)

- **Erasure** (`keel/erase.h`): `erase(module)` builds a new module holding every exec function and nothing else. Spec fns and lemmas, every contract, loop invariants and `decreases`, asserts, ghost lets and lemma calls are not copied. Types and locals are copied whole, so LocalIds keep their meaning. `residue(module)` re-checks the result from the erased module alone. The erase pass in `keel build` turns any residue, or HIR the validator rejects, into an internal error, and ERASE-001 checks the same on generated programs. `keel check --dump-exec` prints the erased HIR.
- **The C backend** (`keel/cgen.h`) emits one C11 translation unit from the erased module:
  - forward declarations, then each function in source order, named `keel_<module>_<fn>`
  - locals named `<name>_<LocalId>`, so a Keel name that is a C keyword is harmless
  - `#line` before each statement, naming the `.kl` file as given
  - `keel_program_main` calling `fn main()`

  Three rules keep it free of undefined behaviour and in Keel's evaluation order:
  1. **Calls are statements** whose results go into temporaries, so no operand or argument contains a call and C's unspecified evaluation order has nothing to reorder. The right side of `&&`/`||` that needs statements is emitted inside an `if`, so short-circuiting holds.
  2. **Proven operations are plain C.** V0003 proved the result fits, and integer promotion of narrow types cannot overflow `int` when it does.
  3. **Wrapping operators and left shifts are done in `uint64_t`** and read back into the type. Unsigned conversion is modulo by definition. Signed read-back is implementation-defined in C11 (modulo on gcc and clang), never undefined. Signed `>>` is the compiler's arithmetic shift (implementation-defined; tested).

    A construct only later waves compile (structs, enums, `match`: W3) is a *problem*, which the codegen pass turns into an internal error. Only proven programs reach the backend, and the prover rejects what it cannot prove with V0011.
- **Strings** are `keel_str` (pointer and length). A literal is decoded from its token's escapes into bytes, then written as a C literal with every byte that is not plain ASCII (and `"`, `\`, `?`) as an octal escape. Embedded NUL bytes survive because `KEEL_STR` uses `sizeof`.
- **Build** (`keel build`): the C and the runtime shim, embedded in `keel` at build time, are written to `.keel/build/c/`, and `$CC -std=c11 -O1|-O2` compiles them. `$CC` may carry options. A non-zero exit is C0001 with the command and the compiler's output, exit 4. A program without `fn main()` is C0002. `keel run` builds, then runs the binary with the remaining arguments, copying its stdout and returning its exit status (128 + n for a death by signal n).
- **Differential testing** (`tests/run/`): `run_matrix.sh` builds each program with gcc and clang at -O1 and -O2, and with ASan and UBSan, all with `-Wall -Wextra -Werror -pedantic`. Every build must print the same, and a sanitizer report fails it. This is the acceptance test of KEEL-053 ("compiles warning-free with -Wall -Wextra on gcc and clang") and the sanitizer pass of section 6.

## 8. As built: loops, arrays and slices (KEEL-056)

**Types.** Struct typedefs come out on demand, before the declarations, each one after the types it contains:

| Keel | C |
|---|---|
| `[T; n]` | `typedef struct keel_arrN_T { T v[n]; } keel_arrN_T;` (`[T; 0]` holds one unused element, since C has no zero-length arrays) |
| `&[T]`, `&mut [T]` | `typedef struct keel_slice_T { T* ptr; uint64_t len; } keel_slice_T;`, one struct for both |
| `&T`, `&mut T` (T not a slice) | `T*` |

Two deviations from the table in section 3:

- **`T* ptr`, not `const T* ptr`.** `const` would only repeat what the proofs already guarantee, and one struct per element type means `&mut [T]` passes as `&[T]` with no conversion.
- **`uint64_t len`, not `size_t`.** That is what `usize` is everywhere else.

`restrict` on `&mut` waits for the ownership checker (W4), which is what proves the non-aliasing.

**Expressions.**

- **Indexing** `a[i]` reads through as many references as `a` has. It becomes `.v[i]` on an array and `.ptr[i]` on a slice or `str`, with no check (V0004 proves it).
- **Slicing** `a[i..j]` and `a[i..=j]` build a fat pointer `{elems + i, j - i}`. `.len` of an array is its constant.
- **`&[T; n]` to `&[T]`** is the one conversion. It has no HIR node: the backend applies it wherever a value meets a typed slot (an argument, `let`, assignment, `return`, a block's or branch's value), as `{(p)->v, n}`.
- **Literals:** `[a, b]` is a compound literal of the array struct. `[x; n]` evaluates `x` once into a temporary, then copies it into each element.
- **`&` of a value** that is not a place names a temporary in the current scope. References are second-class (keel-ownership(7)), so it cannot outlive that scope.

**Statements.**

- **`while c { body }`** becomes `for (;;) { <c's statements>; if (!(c)) break; <body>; <step> }`. The condition's calls therefore run before each test, in order. A `for`'s step (from its desugaring) runs after the body, and again before each `continue`. The inclusive form's step includes the `break` that stops at the end, so `0u8..=255` ends instead of wrapping.
- **Assignment through a place** (`a[i] = v`, `*p = v`): the place is evaluated once, before the value. `a[f()] += 1` calls `f` once: the value's left kid is the same HIR node, and it reads the place already computed.
- **Clang's `-Wparentheses-equality`** rejects `if ((a == b))`. An `if` condition loses one outer pair of parentheses when that pair spans the whole condition.

**Tested ahead of the prover.** `keel build` builds only proven programs, and loops and indexing are V0011 until KEEL-036 and KEEL-037. So `tests/tools/cgendump.cpp` (`%{cgendump}`) emits the C of a program that only type-checks, and `run_matrix.sh <keel> <file> <cgendump>` runs it through the full matrix: gcc and clang, -O1 and -O2, ASan and UBSan, `-Werror -pedantic`.

- **The corpus** is `tests/run/unproven/`: loops, arrays, slices, and the example `max_of.kl`. (`sum.kl` was here until KEEL-036 proved it: it is `tests/run/sum.ktest` now.)
- **Its programs must be correct on their own:** with no proof, the sanitizers are what catch an out-of-bounds index.
- **Each test moves to `keel run`** once its program proves.

## 9. As built: modules (KEEL-025)

Functions are mangled `keel_<package>_<fn>` for the root's and `keel_<package>_<module>__<fn>` for another module's (`util.num` gives `util__num`), so same-named private functions of two modules stay apart. A generic's instance adds its type arguments as its types' C names spell them, module and all: `Vec.push` at `<u32, SysAlloc>` is `keel_<pkg>_std__vec__Vec__push___u32__std__alloc__SysAlloc_`, so instances over two modules' same-named types stay apart too (BUG-0085). Only the root's `fn main()` is the program's entry. Each function's `#line` names its own module's file.

**Reserved first words (BUG-0033).** The runtime's and the backend's own names are `keel_<word>_...` too (`keel_test_main`, `keel_std_io_print`, `keel_panic_str`, `keel_eq_...`, `keel_arr4_u32`). A package whose name is one of those words gets a trailing `_` in C (`keel_test__main`), so no user name can meet them. A new runtime name with a new first word joins the list in `package_part`.

## 10. As built: structs, enums and match (KEEL-057)

**Types.** One typedef per instance, emitted on demand like the array structs, each after the types it contains:

| Keel | C |
|---|---|
| `struct Point { x: i32, y: i32 }` | `typedef struct keel_<pkg>_Point { int32_t x; int32_t y; } keel_<pkg>_Point;` |
| `enum Shape { Circle(u32), Rect(u32, u32), Dot }` | `typedef struct keel_<pkg>_Shape { uint32_t tag; union { struct { uint32_t _0; } Circle; struct { uint32_t _0; uint32_t _1; } Rect; } as; } ...;` |
| `Option<u32>` | `keel_<pkg>_Option_u32`: one struct per instance, the payload's `T` substituted |
| a refinement `type Small = u8 where ...` | its base, `uint8_t`: the `where` was proven |

- **Names.** A type in another module carries the module, as functions do (`keel_app_geo__Point`). A field or variant whose name C or the runtime's headers reserve (`int`, `default`, `bool`, `stdout`, and the enum's own `tag` and `as`) gets a trailing `_`.
- **The tag is `uint32_t`, not `uint8_t`** as section 3's table has it: no enum is limited to 256 variants, and the layout is not an ABI yet (`@repr` is W5).
- **Nothing in C is empty.** A unit field or payload has no member (it is evaluated and dropped). A variant with no payload has no union member, and an enum with no payload anywhere has no union. A struct with no member holds one `uint8_t unused`.
- **By value.** Structs and enums are passed, returned and assigned by value, like the array structs; `&self` and `&mut self` are pointers.

**Expressions.**

- **A struct literal** is a compound literal with designated fields, in declaration order. The kids' statements have already run in source order (rule 1), so C's unsequenced initializers have nothing to reorder.
- **A field** `x.f` reads through as many references as `x` has: `(*self_0).len`. It is an lvalue, so it is also a place for assignment and for `&` / `&mut`.
- **A variant** is `{.tag = n, .as.V = {._0 = a, ...}}`.
- **`==` and `!=` on an enum** call `static inline bool keel_eq_<pkg>_<type>(a, b)`: the tags, then the variant's payload element by element, nested enums through their own function. Structs are not comparable in compiled code (T0001).

**`match`** is an if-chain, not the `switch` of section 3's table:

```c
T copy = <subject>;                    // evaluated once (or T* r = <reference>, below)
if (<pattern test>) {                  // no side effects: tags, fields, literals, ranges
    <bindings, copied out of copy>
    if (<guard>) {                     // when the arm has one
        <body>; target = <value>;
        goto keel_match_N;
    }
}
...
{                                      // the last arm, unguarded: the default, untested
    <bindings>; <body>; target = <value>;
    goto keel_match_N;
}
keel_match_N:;
```

- **Why not `switch`:** arms have guards and nested patterns, and two arms can test the same tag (`Rect(w, h) if w == h`, then `Rect(w, h)`). gcc and clang turn the chain into a jump table at -O1 anyway.
- **Why `goto`:** a `do { } while (0)` with `break` would capture a Keel `break` in an arm, which must reach the loop around the `match`.
- **Range patterns** compare in 64 bits, signed or not as the type, and leave out a bound at the type's own end, so no comparison is always true (-Wtype-limits under -Werror).
- **Bindings copy:** the checker binds by value (the subject is dereferenced), so matching on a copy changes nothing.
- **The last arm is the default** when it has no guard (BUG-0070, KEEL-111's follow-up). T0005 counts the unguarded arms only, so a value no earlier arm took matches the last one, and testing its tag again only costs instructions. In std.map's probe loop that was two per slot. A guarded last arm is still tested, and falling past it is `keel_unreachable()`. Such an arm is always W0004, since only an earlier arm that matches everything makes the match exhaustive. An Opaque subject (never exhaustiveness-checked) keeps the old form.
- **Through a reference.** `match *r` or `match r`, with `r: &T` or `&mut T` and no arm guarded, holds `r` and reads `(*r)` instead of copying `*r`. With no guard, none of the program's code runs between the first tag test and the last binding. Tests and bindings are cgen's own, and an arm binds before its body runs, so a body that writes through `&mut` comes after every read of the subject. So every read sees what the copy would hold, and the C compiler can load a payload only in the arm that binds it. With a guard, which is the program's code and runs between tests, the subject is copied first.

**Tested** by `run/data.kl`, `run/ring.kl` and `run/match-codegen.kl` through the whole matrix of section 8, and by the golden `regress/cgen/shapes.ktest`.

## 11. As built: `--paranoid` (KEEL-059)

`keel build --paranoid` and `keel run --paranoid` pass one flag to erasure and the backend (`erase::Options`, `cgen::Options`). keel-build(1) PARANOID is the user's contract; this is how it is met.

**Where the checks go.** Each check is a statement emitted right before the operation it guards, after the operation's operands were computed (rule 1), so it sees exactly the values the operation will use:

| Obligation | C |
|---|---|
| V0003 `+ - *` | `T r = 0; if (__builtin_add_overflow(a, b, &r)) keel_trap(...)`: the exact result or a trap. gcc and clang both have the builtins; narrow types are checked against their own range, not `int`'s |
| V0003 unary `-` | `__builtin_sub_overflow(0, x, &r)` |
| V0009 | `b == 0`, then for a signed type `b == -1 && a == INTn_MIN`, before `/` and `%` |
| V0015 | `(uint64_t)n >= width` (a negative amount is huge as `uint64_t`) |
| V0010 | only the comparisons that can fail for the source type (`x < 0` for signed to unsigned, `(int64_t)x < MIN`, `x > MAX`), so none is always false under `-Wtype-limits` |
| V0004 | `(uint64_t)i >= len` before `a[i]`; `lo > hi \|\| hi > len` (inclusive: `hi >= len \|\| lo > hi + 1`) before a slicing |
| V0008 | `if (!(c)) keel_trap("assertion failed", ...)` for an assert erasure kept |

The wrapping operators need no check. `keel_trap(what, where)` is in the runtime: `panic: <what> at <file>:<line>:<col>`, exit 101, like `keel_panic`. `where` is the operation's span, the file as `#line` names it.

**Asserts.** In the proof an `assert` reads its arithmetic mathematically (keel-arith(7)), indexes without bounds, and may call spec functions. C can only check an assert it computes exactly, so erasure keeps those built of comparisons, `&&`, `||`, `!` on bool, exec locals, fields, consts, literals, `.len` and enum variants, with `==` only on integers, bools and enums of them (`erase::runnable`). A kept assert and its condition become exec code, so the residue check still holds; every other assert is dropped as before.

**Tests.** `run_matrix.sh` builds every program of the run corpus with `--paranoid` too (`keel run --paranoid`, and the paranoid C under gcc and clang, plain and with the sanitizers): it must print the same, which is the "same output on valid programs" law. `run/paranoid.ktest` gives each kind of check a program that breaks it, unproven through cgendump (`--paranoid` as a third argument), since no proven program can until `trusted fn` (W5); each stops with the expected message under gcc and clang at -O0 and -O2.

## 12. As built: `keel test` (KEEL-060)

Erasure drops test functions unless `erase::Options::tests` keeps them; `keel build` and `keel run` never see them. Under `keel test` the backend gets the filter (`cgen::Options::tests`):

- each test function is `keel_<pkg>_<module>__test_<k>`, numbered in source order;
- `expect(c)` is `if (!(c)) keel_expect_failed("<file>:<line>:<col>");`;
- the program is not `fn main()` but a harness: the names and functions of the tests whose names contain the filter, in two static arrays, and `keel_program_main` calls `keel_test_main(names, fns, n, filtered)`.

**The runtime** runs each test under `setjmp`. `keel_expect_failed`, `keel_panic`, `keel_panic_str` and `keel_trap` print their message and then `longjmp` back when a test is running (`keel_test_jump`), so a failure ends only its test; outside a test they exit 101 as before. That pointer is the runtime's one piece of global state. It is sound to go on after a failure because a W3 program has no globals: the next test starts from nothing the failed one touched. `keel_test_main` prints `ok`/`FAILED` per test and the counts, and exits 0 or 1, which `keel test` passes on.

## 13. As built: drops (KEEL-073)

The backend gets HIR already elaborated (architecture 06 section 12), so it decides nothing about drops; it writes what it is given.

- **`Drop` statements** call the type's drop function on the place: `keel_m_drop_N(&(x));`. One with a flag is `if (flag) { ... }`. A flag is an ordinary `bool` local.
- **`Temp` expressions** declare their local where they are evaluated, `T t = <value>;`, and stand for it. Calls are already statements (rule 1), so the order of evaluation does not change.
- **Drop functions**, one `static void keel_m_drop_<type>(T* p)` per type that needs one, after the prototypes, each after those it calls. A struct's runs its `impl Drop`'s `drop` (if it has one) and then each field that needs dropping, in declaration order. An enum's runs its `drop`, then switches on the tag to drop the current variant's payloads. An array's drops each element from the first. A refinement's is its base's.
- **Pinned by:** `regress/cgen/drops.ktest` (a golden: the three kinds, a flag set where a field moves and tested where its struct goes); `run/drops.kl`, `run/drops-more.kl`, `run/drops-places.kl` and `run/drops-flags.kl` run on every compiler and level of the matrix, and under ASan and UBSan in that preset.

## 14. As built: Vec and Box (KEEL-074)

- **Types.** A Vec<T> is `struct { T* ptr; uint64_t len; uint64_t cap; }`, and a Box<T> is `struct { T* ptr; }`, per instance.
- **Their functions** are written by the backend, per instance, between `TRUSTED BEGIN` and `TRUSTED END` in cgen.cpp (`builtin`, `vec_builtin`):
  - Allocation calls `malloc` or `realloc` (`<stdlib.h>`, from `keel_rt.h`). A failure, and a size that would overflow, are `Err(OutOfMemory)`. A value that cannot be stored is dropped first.
  - `push` doubles the capacity, starting at 4.
  - `set` and `Box.set` drop what they replace.
  - `into_inner` frees the box and returns its value.
- **Drops.** A Vec's drop function drops its elements in order, then frees the buffer. A Box's drops its value, then frees it.
- **Budget.** At most 300 lines with the contracts of `std/vec.kl` and `std/box.kl` (`regress/cgen/trusted-budget.ktest`).
- **Pinned by:** `run/vec.kl` on the whole matrix, ASan's leak checker included (the ticket's acceptance), and the drop runs.

## 15. As built: comparisons with a fixed answer (KEEL-091)

Generic code instantiated at an unsigned type compares unsigned values with 0 (`x >= 0`, `b < 0`, from `T: Int` bodies). GCC rejects these under `-Wtype-limits -Werror` ("comparison is always true"). `unsigned_zero()` recognizes the four forms, an unsigned operand against a literal 0, and `binary()` emits `((void)(x), 1)` or `0`: the operand is still evaluated, and the answer is the one C would give. `run/num.kl` runs the instances on the whole matrix.

## 16. As built: std.slice's swap (KEEL-092)

`swap(a, i, j)` is std.slice's one trusted function. `builtin()` sends std.slice's functions to `slice_builtin`, which writes a bitwise exchange through a temporary: `T t = a.ptr[i]; a.ptr[i] = a.ptr[j]; a.ptr[j] = t;`. Nothing is dropped, since both values stay in the slice, and `i == j` changes nothing. It counts in the trusted-code budget (`regress/cgen/trusted-budget.ktest`). Every other std.slice function, both sorts included, is Keel code.

## 17. As built: raw pointers (KEEL-080)

- **Types and reads:** `*T` and `*mut T` are both `T*` in C. `*p` is `(*p)`.
- **`p.add(n)`** is `(p + n)`, C's pointer arithmetic in elements. It is never overflow-checked, even under `--paranoid`.
- **Casts** between references and pointers are C casts. Casts to and from addresses go through `uintptr_t`.
- **`slice_from_raw(p, n)`** is the fat-pointer literal `{p, n}`.
- **A trusted block** is an ordinary C block, and a trusted fn's body is compiled like any other, with `--paranoid`'s checks kept in both (`run/paranoid-trusted.ktest`).

## 18. As built: externs and exports (KEEL-081)

An extern is a prototype bound to its C symbol by an asm label (`KEEL_SYM`), and has no definition. An export gets a wrapper under its C name that checks its `requires` (`entry_checks`) and calls the mangled function. See 14-systems-layer.md section 6.

## 19. As built: inline assembly (KEEL-082)

An asm is `__asm__ volatile` with each operand in a local: register variables for named registers, declared just before it, and outputs copied to their places after. `{n}` is renumbered to GNU's outputs-first order, and other `%` are doubled. See 14-systems-layer.md section 7.

## 20. As built: layouts and placement (KEEL-083)

Packed and aligned typedefs carry a `_Static_assert` of Keel's layout for each @repr(C) type, all emitted. Naked and sectioned functions carry attributes, and placed consts are `used` static objects. See 14-systems-layer.md section 8.

## 21. As built: freestanding targets (KEEL-084)

With `Options::freestanding`, the C has no `keel_program_main`, and ends with `keel_panic_hook`, which calls the `@panic_handler` function. `fn main()`, `std.io` and the program's own Vec and Box locals are reported in `Output::hosted_only` and become C0003. The driver compiles the C with `rt/keel_rt_free.c`, the freestanding runtime that CBMC proves (RT-001, RT-002). See 14-systems-layer.md section 9.

## 22. As built: device registers (KEEL-085)

std.mmio's `Reg<T>` is a built-in type like Vec and Box. Its C is a struct of one `volatile T`, so every `read` and `write` is one volatile access the C compiler keeps as written (`regress/cgen/mmio-volatile.ktest`). `at` is a cast of the address. The code sits between `DEVICE BEGIN` and `END`, apart from Vec's and Box's trusted region, with its own budget of 50 lines. See 14-systems-layer.md section 10.

## 23. As built: benchmarks and linkage (KEEL-061)

**Benchmarks.** bench/ measures keel's C against C written by hand (bench/README.md):
- **The suite.** Six benchmarks: std.slice's `sort`, `insertion_sort` and `binary_search`, a ring buffer, a decimal parser and a hash table. Each is a proven Keel program and the same algorithm in C; sort is also measured against C's `qsort`.
- **Fair by construction.** Every program prints a checksum of its work, and all of a benchmark's must agree (`bench/checksums`, in every build).
- **Two measures.** `bench/run.py` measures CPU time (the fastest of N interleaved runs) and instructions executed (cachegrind: exact, the same on every run).
- **The gate.** Keel must be within 5% of C on both. `tools/ci/lane.sh bench` enforces that locally; nightly CI runs it as a report, failing only beyond 15%, since shared runners are noisy.
- **Layout luck.** On Intel CPUs with the JCC-erratum microcode (Skylake to Cascade Lake), a jump that crosses or ends on a 32-byte boundary runs slower. Two builds of the same algorithm can then differ in CPU time by 9% because of where gcc put one jump: parse did, at 1.09 (BUG-0072). On x86-64 the time run builds both sides with `-Wa,-mbranches-within-32B-boundaries` when the assembler has it (`--no-jcc-pad` turns it off), and records it as `cflags`. Users' builds are unchanged. The instruction run needs no padding: it counts instructions, not where they sit.
- **The trend.** bench/history.json keeps the recorded runs, and the site charts them (bench.html).

**Linkage.** The first measurement found the hash table 6% to 9% slower than C. It ran 27% more instructions, because `Table.get` was not inlined into its only caller: GCC inlines a function called once only when it is `static`, and every Keel function had external linkage.
- **Now:** each function is declared and defined `KEEL_FN` (keel_rt.h: `static __attribute__((unused))`, so a function nothing calls is no warning under `-Wall -Werror`).
- **The exceptions** keep external linkage, because something outside the C file may need their symbol:
  - `@export`'s wrapper, under its C name;
  - `keel_program_main` and `keel_panic_hook`, which the runtime calls;
  - naked and `@section` functions, which a linker script or assembly may place or call by symbol.
- **The result:** the table's instruction count went from 682M to 537M, against C's 535M.
- **Tests:** `cgen/linkage: static (KEEL_FN) unless C outside the file may call it (KEEL-061)`.

**The acceptance run.** It measured, against the same algorithm in C:
- **Instructions:** sort 1.022, insertion 1.001, search 0.984, ring 0.952, parse 0.929, hashmap 1.004. Sort against qsort is 0.802.
- **CPU time:** every ratio within 1.05, on a run recorded on a 2-CPU shared machine.
- **Since KEEL-132** std.map keeps dense values with an index of positions, and hashmap.c follows (the same two lookups on an insert). Its lookup reads the slot once, from inside the probe loop: hashmap is 0.94 instructions against that C.
- **Insertion sort** runs twice as fast as its C, with the same instruction count: the difference is in how GCC lays out the branches of each version, not in work skipped. The checksums match.
