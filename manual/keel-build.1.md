---
title: keel-build(1)
section: manual
man: "1"
summary: Prove and compile to a native binary.
---

# keel-build(1)

## NAME

keel-build: prove and compile to a native binary

**Available:** W1

## SYNOPSIS

```sh
keel build [options] [path]
```

## DESCRIPTION

Runs keel-prove(1), erases ghost code, emits C11 into `.keel/build/c/`, and invokes the C compiler. Output: `.keel/build/<name>` (or `.elf` for freestanding). The C compiler is taken from `keel.toml` `build.cc`, then `$CC`, then `cc`.

**A package** (no `path`, or a package directory: keel.toml(5) FINDING THE PACKAGE) builds `src/main.kl` with its `keel.toml` settings: `.keel/build/` is under the package root, `<name>` is `package.name`, and `build.cc`, `build.opt`, `proof.timeout_ms` and `proof.jobs` apply. A command-line option wins over keel.toml. A library package (`src/lib.kl`) has no program to build: `C0002`, as for a file with no `main`.

**There is no way to build without proving:** an obligation that is not proven stops the build with its `V` diagnostic, and no C is written.

**In W1** `keel build <file.kl>` builds one file into a hosted program:
- `.keel/build/` is in the current directory (or the `-C` directory), and `<name>` is the file's name without `.kl`.
- The C goes to `.keel/build/c/<name>.c`, beside the runtime shim `keel_rt.h` and `keel_rt.c`, which `keel` carries inside itself.
- The program needs a `fn main()` with no parameters that returns `()`; without one the build fails with `C0002` (`--emit c` does not need one).
- `$CC` may hold a command with options (`CC="clang -fsanitize=undefined"`). It is called as `$CC -std=c11 -O1 <files> -o <output>` (`-O2` with `--release`, and `-O<build.opt>` when keel.toml sets it).
- When the C compiler fails on the generated code, that is a bug in keel (`C0001`, exit `4`), and its output is shown.

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=human|json|sarif` | Diagnostic format (default human; json emits one object per line; sarif one SARIF 2.1.0 log). See keel-diagnostics(5) |
| `-q, --quiet` | Only print errors |
| `--color=auto|always|never` | Colour output |
| `--release` | Optimize (-O2); default for build is -O1 |
| `--emit c` | Stop after writing C files |
| `-o <file>` | Output path |
| `--timeout <ms>`, `--fail-fast` | As for keel-prove(1) |
| `--target <t>` | `native` (the default), `freestanding-x86_64` or `freestanding-riscv64` (TARGETS, W5). It overrides keel.toml's `build.target` |
| `--paranoid` | Also check at run time what was proven: overflow, bounds, division, casts, shifts and `assert` (PARANOID). W3 |

## TARGETS

`native` builds a hosted program: the C has libc, starts at `fn main()`, and runs with keel-run(1).

The two freestanding targets build code with no operating system under it, a kernel or firmware (W5, KEEL-084):

| Target | C compiler, when keel.toml's `build.cc` is not set | Flags keel adds |
|---|---|---|
| `freestanding-x86_64` | `$CC`, then `cc` | `-m64 -mno-red-zone -mgeneral-regs-only` |
| `freestanding-riscv64` | `clang --target=riscv64-unknown-elf` | `-march=rv64gc -mabi=lp64d -mcmodel=medany` |

- **Every freestanding build adds** `-ffreestanding -fno-stack-protector -fno-pic`, with `-O` as for native.
- **A riscv64 `build.cc`** must itself compile for riscv64 (`riscv64-unknown-elf-gcc`, or a clang command with its own `--target`): keel adds no `--target` to it.
- **What it makes:**
  - **No linker script:** one relocatable object, `.keel/build/<name>.o`, holding the program and its freestanding runtime, for your own link.
  - **With keel.toml's `build.linker_script`:** a linked `.keel/build/<name>.elf`, made with `-nostdlib -static -no-pie -T <script>`. `build.boot`, an assembly file, is linked first; riscv64 links with `ld.lld`.
- **`-o`** names the output in both cases. `keel run` and `keel test` need a native target.

A freestanding program:

- **Has no `fn main()`.** It exports an entry point (`@export("kmain")`, keel-trusted(7)), which the boot code or the linker script names. A `main` is `C0003`.
- **Uses no `std.io` and no heap.** `std.vec`, `std.box`, and anything that allocates are `C0003` (std(3) LAYERING). Every other module, and every proof, is as for native.
- **Ends a panic in its handler.** A `panic`, a failed `--paranoid` check or an `unreachable` reached calls the program's `@panic_handler` function, if it has one, with the message and the source position (keel-layout(7)). Then, or if there is none, the runtime halts by spinning forever. No message is printed: there is nowhere to print it.
- **Carries a small runtime,** `keel_rt_free.c`, beside the C:
  - `memcpy`, `memmove`, `memset` and `memcmp`, which C compilers call even in freestanding code;
  - the panic entry points.
  - CBMC proves each function memory-safe and correct (RT-001: `tests/cbmc/`).

## PARANOID

`--paranoid` keeps a run-time check for each safety obligation that compiled code can break, on top of its proof. A proven program prints the same with and without it; it is slower and larger. The checks are a defence against a gap in what was proven: a bug in keel, or a `trusted fn` or `trusted` block whose contract or `assume` is false (keel-trusted(7)). The checks are kept in trusted code too.

| Proven by | Checked at run time |
|---|---|
| V0003 | `+`, `-`, `*` and unary `-` stay in their type (the wrapping operators need no check) |
| V0004 | `a[i]` has `i < a.len`; `a[lo..hi]` has `lo <= hi <= a.len` |
| V0009 | a divisor (of `/` and `%`) is not zero, and a signed `MIN / -1` does not happen |
| V0010 | a narrowing `as` keeps the value |
| V0015 | a shift amount is below the type's width |
| V0008 | an `assert` that C computes exactly as the proof reads it: built only of comparisons, `&&`, `||`, `!` on `bool`, variables, fields, constants, literals, `.len` and enum variants. An `assert` with arithmetic (mathematical in an assert: keel-arith(7)), indexing, a call, a quantifier, `old` or a `seq`/`set`/`map` is proven only |

A check that fails stops the program as `panic` does (keel-functions(7) BUILT-INS): standard error gets `panic: <what> at <file>:<line>:<col>`, and the exit status is `101`. `<what>` is one of `arithmetic overflow`, `index out of bounds`, `division by zero`, `division overflow`, `cast loses information`, `shift amount too large`, `string slice inside a character` (std.str(3)) and `assertion failed`. A failed check never wraps or saturates (Q-03).

Contracts (`requires`, `ensures`, invariants, refinements) are not checked at run time: most are not compiled code.

## EXAMPLES

```sh
keel build --release examples/add.kl && .keel/build/add
keel build --emit c examples/add.kl && ls .keel/build/c
keel run --paranoid examples/sum.kl
```

## EXIT STATUS

`0` success · `1` errors in the source · `2` bad invocation or project · `3` internal compiler error · `4` C compiler failed on generated code (a Keel bug).

## SEE ALSO

[keel-run(1)](keel-run.1.md), [keel.toml(5)](keel.toml.5.md)
