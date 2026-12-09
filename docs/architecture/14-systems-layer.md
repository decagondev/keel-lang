---
title: Systems Layer
section: architecture
summary: Trusted code, inline assembly, MMIO, memory layout, FFI, freestanding targets and booting.
---

# Systems Layer

An OS needs to touch hardware. Keel allows it **only** in `trusted` code, gives that code contracts, and lets everything above it be proven.

## 1. The trust boundary

```mermaid
flowchart TB
    subgraph proven["Proven code (most of the kernel)"]
        sched["scheduler laws"]
        alloc["page allocator laws"]
        drv["driver logic: typestate, bounds"]
    end
    subgraph trusted["trusted (audited, under 5%)"]
        mmio["Reg~T~.read / write"]
        asm["asm: cli, sti, hlt, context switch"]
        pt["page-table writes"]
    end
    subgraph hw["Hardware"]
        dev["devices"]
        cpu["CPU state"]
    end
    proven -->|"calls via contracts only"| trusted
    trusted --> hw
```

## 2. Constructs

| Construct | Meaning |
|---|---|
| `trusted fn f(..) requires P ensures Q { body }` | Body is not verified. Callers must prove `P` and may assume `Q`. |
| `trusted { ... }` | Unverified block inside a normal function. Its effect on locals must be stated with `assume`. |
| `*T`, `*mut T` | Raw pointers. Only usable inside trusted code. |
| `asm("...", in(reg) x, out(reg) y, clobber("memory"))` | Inline assembly. Trusted only. |
| `extern "C" fn` | C function. Implicitly trusted. A contract may be attached. |
| `@repr(C)`, `@packed`, `@align(N)` | Exact layout for hardware and FFI structs. |
| `@export("name")`, `@section(".text.boot")`, `@naked` | Linkage and placement control. |

## 3. MMIO with contracts

```keel
@repr(C)
struct Uart { data: Reg<u32>, status: Reg<u32> }

/// Non-blocking send: returns false if the transmitter is busy.
fn put(u: &Uart, b: u8) -> bool {
    if u.status.read() & TX_READY == 0 { return false }
    u.data.write(b as u32)
    true
}
```

`Reg<T>.read` and `.write` are the only trusted parts (two `volatile` accesses in `std.mmio`). `put` is ordinary proven code. Polling loops that may spin forever are marked `@may_diverge`, which exempts that function from the termination proof only. Section 10 has what was built: `@may_diverge` is still to come, so the built driver bounds its wait.

## 4. Freestanding targets

```mermaid
flowchart LR
    src[".kl kernel"] --> keel["keel build --target freestanding-x86_64"]
    keel --> c["C with -ffreestanding"]
    c --> obj["objects"]
    ld["linker script (user-supplied)"] --> link["ld"]
    obj --> link
    link --> img["kernel.elf"]
    img --> qemu["qemu-system-x86_64 -kernel"]
```

There is no `std.io` and no heap on freestanding targets; `std.mmio` is section 10. A panic calls a user-provided `@panic_handler fn`. Section 9 has what was built.

## 5. Wave 8 additions: effects and concurrency

These are reserved now so the syntax does not need to change later:

- Effect annotations: `fn irq_handler() effects(!block, !alloc)`. The compiler rejects calls to functions that might block or allocate.
- `Atomic<T>`, `SpinLock<T>` with ghost ownership tokens, so a lock gives `&mut T` access in proofs.
- Interrupt-safe sections: `with_irqs_off { }`.

## 6. As built: extern "C" and @export (KEEL-081)

- **Syntax.**
  - Attributes are parsed on every item: `ast::Item::attrs`, each `@name` with optional expression arguments.
  - `extern "C" fn` is an `ast::FnItem` with `is_extern` and its ABI string, and no body. A `...` among its parameters is P0002.
  - The checker gives the attributes meaning: `@export` only, so far. Every other attribute is T0001 until KEEL-083.
- **Checks** (`types.cpp`, Linkage), all T0001:
  - **The ABI:** `"C"` only.
  - **An extern's shape:** no body, type parameters, `decreases`, or impl.
  - **What `@export` goes on:** a function written in Keel, not spec, not a method, not generic.
  - **The exported name:** a C identifier, not a keyword, not `main`, not starting with `_` or `keel_`, and once per program.
  - **Signature types** (`abi_type`): integers, `bool`, pointers to those, and `()` as a result.
- **Lowering:**
  - Sets `hir::Function::is_extern` and `export_name`.
  - Once the module is lowered, each export's `requires` must be `hir::runnable`, the predicate a paranoid assert already used, now moved from erase into the HIR library.
- **Proof:** an extern is bodyless, so it gets no VC of its own. Its calls prove its `requires` and assume its `ensures`. It is a writer (`writers()`), so a call makes the caller's exposed locals unknown (keel-trusted(7) What a pointer may write).
- **Erasure:** keeps an export's `requires` as exec code in `entry_checks`.
- **C:**
  - **An extern** is a prototype under its usual mangled name, bound to its C symbol with `__asm__(KEEL_SYM("name"))`. `KEEL_SYM` (keel_rt.h) adds `__USER_LABEL_PREFIX__`. The C type never meets a header's prototype of the same function, and two modules may declare one symbol.
  - **An export** keeps its mangled function, called directly by Keel. Beside it is a wrapper named `name` that runs each entry check with `keel_trap("requires of name broken by its C caller")`, in every build mode, then calls it.
- **Tests:**
  - `run/extern.kl` (the matrix: libc `write`, `strlen`, `abs`, an export called back through its symbol);
  - `run/export-from-c.ktest` (a C file linked beside the generated C);
  - `run/extern-requires.ktest` (the entry check in debug and release);
  - `proofs/must_pass/extern.kl` and `proofs/must_fail/extern-soundness.kl`;
  - `regress/types/data/extern.kl` and `export-requires.kl`;
  - `regress/parse/extern-variadic.kl`.
- **Not yet:**
  - linking C sources from `keel build`: a C caller is built beside the emitted C for now;
  - `@export` on a const, `@repr(C)` structs, and freestanding entry points (KEEL-083, KEEL-084).

## 7. As built: inline assembly (KEEL-082)

- **Syntax.**
  - `ast::AsmExpr` holds the template token and the operands: `ast::AsmOperand`, with a direction (in, out, inout, clobber), a register string or none for `reg`, and a value.
  - The parser takes `in` as the keyword and `out`, `inout`, `clobber` and `reg` as identifiers in that position.
- **Checks** (`types.cpp` `asm_expr`):
  - **Trusted code only:** T0011 elsewhere.
  - **The template** goes through `hir::split_asm`, shared with codegen. `{n}` and `{}` are operands, and `{{`/`}}` are braces.
  - **Operand types:** what `abi_type` allows.
  - **Outputs** are places (`is_place`) that `place_type` lets be written: T0006 otherwise.
  - **Registers** are identifiers, named once, and not also clobbered.
  - **Modes:** an asm in a spec context, an `assume`'s block, is T0001 (modes.cpp).
- **HIR:** `ExprKind::Asm` carries the template symbol, `asm_ops` (direction and decoded register), and kids for the non-clobber operands, typed `()`. The validator checks that each out or inout kid is assignable.
- **Ownership:** `RvalueKind::Asm`. The asm is one assignment to a unit temporary that reads its ins and its inouts' places, followed by one Asm-valued assignment to each out or inout place. Every operand is a Copy scalar, so moves and borrows see ordinary reads and writes.
- **Proof** (`vc.cpp` `asm_expr`): the ins are evaluated, and each out or inout place is written a fresh value. Everything else falls under the enclosing trusted block's rule, or the trusted fn's.
- **C** (`cgen.cpp` `asm_stmt`):
  - It is GNU extended asm, `__asm__ volatile`.
  - **Values first:** every in's value is computed into a local first.
  - **Named registers** become register variables (`register T k __asm__("eax")`), declared together just before the asm, so no call runs between them and it.
  - **Numbering:** GNU numbers outputs before inputs, so `{n}` becomes `%` and the operand's GNU number, and every other `%` is doubled.
  - **Constraints:** an out is `"=r"` and an inout `"+r"`; each is copied to its place after the asm.
  - **Clobbers** are passed as written.
- **Freestanding:** `keel_rt.h` includes `<stdlib.h>` only when `__STDC_HOSTED__`. Otherwise it declares `malloc`, `realloc` and `free`, so emitted C compiles with `-ffreestanding`: `run/asm-freestanding.ktest` for x86_64 (gcc, clang) and riscv64 (clang).
- **Tests:**
  - `run/asm.kl` (the host matrix, x86_64);
  - `run/asm-freestanding.ktest`;
  - `proofs/must_pass/asm.kl` and `proofs/must_fail/asm-soundness.kl`;
  - `regress/types/data/asm.kl` and `asm-messages.ktest`, and `regress/parse/asm-syntax.kl`;
  - unit tests for `split_asm` and fmt.

## 8. As built: layout attributes (KEEL-083)

- **Reading and checking** (`types.cpp`, Layout).
  - `read_layout()` reads `@repr(C)`, `@packed` and `@align(N)` on structs and enums right after declaration, so `c_layout()` can judge any field's type whatever the item order.
  - `attributes()` then checks every attribute against its item: what it applies to, its argument, and given at most once. `repr_rules()` checks the @repr(C) rules:
    - C-layout fields;
    - no generics;
    - not empty;
    - an enum without payloads;
    - `@packed` only with `@repr(C)`, never with `@align`, and never around an `@align` type (`aligned_inside`).
  - A reference to a packed field is refused at `&`/`&mut` (`packed_field`).
  - `@section` and `@align` on a const and `@naked` on a fn go to `Typing::placements`.
  - `naked_fn()` requires a trusted fn returning `()` whose body is operand-free asm. Inside it the asm templates are not read for placeholders.
- **`size_of::<T>()` and `align_of::<T>()`** are universe built-ins typed `usize` (`layout_query`), refused on types without a C layout.
  - Lowering makes each an `Int` node and records it in `Module::layout_literals`.
  - Once every Adt is known, `lower()` fills the value from `hir::layout`. Every later stage sees a literal.
- **`hir::layout`** (`hir/src/layout.cpp`) is C's algorithm on LP64:
  - scalars at their size;
  - arrays as N elements;
  - structs with each field at the next multiple of its alignment, and the size rounded to the largest;
  - packed at alignment 1, then `@align` raising it;
  - fieldless enums at 4/4.
- **Static assertions.** `const _ = assert(c)` is an `ast::ConstItem` with `is_assert`, defined without a name, so it repeats. After lowering, `static_assertions()` evaluates each with `compile_time()`, which handles literals, consts, arithmetic, comparisons and logic. False is T0013, naming both sides of a comparison; not computable is T0001.
- **C:**
  - `adt_type` writes `__attribute__((packed))` and `__attribute__((aligned(N)))` (N > 1). After each @repr(C) typedef comes `_Static_assert(sizeof == S && _Alignof == A)`. Every @repr(C) typedef is emitted, used or not, so every build checks Keel's layout against the C compiler's.
  - Functions get `naked` and `section` attributes. A naked body is basic asm, passed as written.
  - A placed const becomes a `static const` object `__attribute__((used, section, aligned))` with a C constant initializer (`static_init`).
- **The C ABI** admits @repr(C) types by value and behind pointers (`abi_type`). Asm operands stay scalars.
- **Tests:**
  - `regress/cgen/layout-law.ktest`: LAYOUT-001, 600 random @repr(C) types per run against gcc and clang.
  - `run/layout.kl`: the matrix, with libc `div` returning a struct, and structs by value and by pointer through exports.
  - `run/layout-freestanding.ktest`: the Multiboot section's bytes, and a naked stub in `.text.boot`.
  - `regress/types/data/layout.kl`, `layout-assert.kl` and `layout-messages.ktest`, and `regress/parse/const-assert.kl`.
  - `proofs/must_pass/layout.kl` and `proofs/must_fail/layout-soundness.kl`.
  - `regress/cgen/layout.ktest`, the golden.

## 9. As built: freestanding targets (KEEL-084)

- **Targets.** `--target`, or keel.toml's `build.target`, sets `CheckOptions::target`; `--target` wins. `freestanding(target)` (driver `build.h`) is every target but `native`.
  - keel.toml's `linker_script` and `boot` are read for freestanding targets only, resolved from the package root (`apply`). `boot` without `linker_script` is D0001.
  - `keel run` and `keel test` refuse a freestanding target before reading the source.
- **Build** (`build_program`, `freestanding_command`):
  - x86_64: `$CC` or `cc` with `-m64 -mno-red-zone -mgeneral-regs-only`; riscv64: `clang --target=riscv64-unknown-elf` with `-march=rv64gc -mabi=lp64d -mcmodel=medany`. Both add `-ffreestanding -fno-stack-protector -fno-pic`.
  - No linker script: one relocatable `<name>.o`, from a unit `<name>.free.c` that `#include`s the program and `keel_rt_free.c`.
  - With one: a static `<name>.elf`, `-nostdlib -static -no-pie -T script`, the boot file first; riscv64 links with `-fuse-ld=lld`.
- **Cgen** (`Options::freestanding`):
  - `fn main()`, `std.io`, and a local of the program's own whose type holds a `Vec` or `Box` (through fields, payloads and type arguments: `allocating`) go to `Output::hosted_only`, once per kind.
  - The codegen pass reports each as C0003 at its span, so they render with the other diagnostics. C0002 (no main) is not reported for freestanding targets.
  - `panic_hook()` defines `keel_panic_hook(msg, at)`, calling the `@panic_handler` function or doing nothing.
- **`@panic_handler`** (`panic_handler_attr`, `types.cpp`): an exec fn of `(str, str) -> ()`, not generic, not a method, no arguments to the attribute, one per program; T0001 otherwise. `Placement::panic_handler`, lowered to `hir::Function::panic_handler`.
- **The runtime,** `rt/keel_rt_free.c`, is embedded like `keel_rt.c` (`runtime_freestanding_source()`).
  - It defines `memcpy`, `memmove`, `memset` and `memcmp`, with gcc's loop-to-call rewrite turned off for the first three (`KEEL_NO_IDIOM`).
  - It defines the four panic entry points, each through `keel_handle`. That calls the hook once, guarded by `keel_panicking`, then halts by spinning.
  - Under `__CPROVER__`, `keel_halt` first calls the harness's `keel_cbmc_halt`, which ends the path; in no build.
- **Verification** (RT-001, RT-002): `tests/cbmc/mem.c` and `panic.c`, checked with bounds, pointer, overflow and unwinding assertions. `cbmc/rt-must_fail.ktest` plants three bugs the harnesses must find.
  - The `cbmc` label is registered when cbmc is found; under `KEEL_CI=1` a missing cbmc is a configure error.
- **Tests:**
  - `run/freestanding.ktest`: objects for both targets, gcc and clang, with no undefined symbols.
  - `run/freestanding-elf.ktest`: an x86_64 ELF from a script and boot file, with no SSE register at -O2.
  - `tests/boot/`: a riscv64 kernel on qemu's virt machine. It prints, and under `--paranoid` its `@panic_handler` runs. Registered when qemu-system-riscv64 is found; required under `KEEL_CI=1` on Linux.
  - `regress/cgen/C0003-*`, `regress/types/data/panic-handler*`, and the driver's unit tests.

## 10. As built: std.mmio (KEEL-085)

- **`Reg<T>`** is std.mmio's `trusted struct`, `hir::Builtin::Reg` (`builtin_of`), like Vec and Box: a type the compiler represents itself.
  - Its argument is `u8`, `u16`, `u32` or `u64`, written out (`register_width`, in `adt_type`). std.mmio's own `impl<T> Reg<T>` is exempt: its `T` is written in the file that declares `Reg` (`std_param`).
  - It is a C-layout type with its `T`'s layout (`c_layout`, `hir::layout`), so register blocks are `@repr(C)` structs whose `_Static_assert` checks it.
  - It owns nothing (`drops`), so no drop glue and no C0003 on freestanding targets (`allocating`).
  - A `Reg` literal is T0001. A `Reg` cannot be moved out of its block (O0007), so it exists only behind the reference `at` returned.
  - It has no model in proofs. `read`'s result is a call's fresh value, and `write` changes nothing seen, because a trusted call without `ensures` says nothing.
- **`at<R>(addr) -> &R`** requires `addr != 0 && addr % align_of::<R>() == 0`.
  - It has no reference parameter, so its result borrows nothing (keel-ownership(7) rule 5) and may be returned.
  - `align_of` of a type parameter is new (keel-layout(7) STATIC CHECKS). The checker records the query unchecked (`has_param`); lowering substitutes each instance's type argument (`layout_literal`) and records the non-generic call that led there (`Pending::origin`). If the instance's type has no layout once every Adt is known, that call gets T0001.
- **The C** (cgen, between `DEVICE BEGIN` and `END`: `register_type`, `mmio_builtin`): a `Reg<T>` is `struct { volatile T v; }`. `read` returns `p->v`, `write` stores through the pointer, and `at` returns `(R*)(uintptr_t)addr`.
  - With std/mmio.kl's contracts this is 45 trusted lines; `regress/cgen/mmio-budget.ktest` holds them to 50.
- **Tests:**
  - `regress/cgen/mmio-volatile.ktest`: two reads stay two loads and two writes two stores at -O2, gcc and clang.
  - `proofs/must_fail/mmio.kl` and `proofs/must_pass/mmio.kl`: what a driver may and may not assume.
  - `regress/types/data/mmio*`: the refusals.
  - `boot/riscv64-virt-uart.ktest`: examples/uart.kl drives qemu virt's 16550 and prints a line.

## 11. As built: the hello kernel and its CI lane (KEEL-086)

- **examples/kernel/hello** is a package: `keel.toml` (freestanding-x86_64, `linker_script`, `boot`), `boot.S`, `link.ld` and `src/main.kl`.
- **Booting.** `boot.S` carries a multiboot 1 header with its address fields (flag bit 16), so QEMU's `-kernel` loads the 64-bit ELF as the header describes, without GRUB. From the 32-bit entry it:
  - identity-maps 1 GiB with 2 MiB pages, which is headroom, since the kernel lies in its first 2 MiB;
  - enables PAE, `EFER.LME` and paging, loads a GDT, and far-jumps to 64-bit code;
  - calls `kmain`, then writes 0x10 to QEMU's `isa-debug-exit` port: status 33.
- **The linker script** keeps the header, code, constants and data in one image starting at 1 MiB, as the header's `load_end` describes it, with the bss after.
- **Keel needs nothing special.** The freestanding-x86_64 target's flags (`-mno-red-zone`, `-mgeneral-regs-only`) mean no SSE state to enable and no red zone.
  - The serial driver is proven over two trusted one-line asm functions, `outb` and `inb`. COM1 is port I/O, which std.mmio does not cover.
  - `@panic_handler` writes 0x11 to the exit port: status 35.
- **CI.** `tools/ci/lane.sh boot <preset>` builds the example with that preset's keel and boots it with a minute's limit, the serial port to a file. It prints the file into the log and fails unless it is `hello from keel` and the status 33. ci.yml runs it on the Linux jobs.
  - The `boot` ctest label has `boot/x86_64-hello.ktest` (gcc and clang at -O2) and `boot/x86_64-hello-panic.ktest` (a false contract caught under `--paranoid`).
  - `proofs/examples.ktest` proves the kernel and examples/uart.kl on every runner, macOS's included.
