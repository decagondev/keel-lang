---
title: "KEEL-084: Freestanding target, CBMC-verified rt"
section: tickets
summary: "freestanding-x86_64 and freestanding-riscv64 targets; rt freestanding build verified with CBMC."
---

# KEEL-084: Freestanding target, CBMC-verified rt

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.3 Freestanding |
| Story | US-07.3: as an OS engineer, I want a freestanding target and a bootable example, so that I can start a kernel today |
| Depends on | [KEEL-081](KEEL-081-extern-c-ffi.md), [KEEL-083](KEEL-083-layout-attributes.md) |
| Status | Done |

## Summary

freestanding-x86_64 and freestanding-riscv64 targets; rt freestanding build verified with CBMC.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-build(1)](../../manual/keel-build.1.md)
- [keel.toml(5)](../../manual/keel.toml.5.md)

## Subtasks

- [x] Target definitions
- [x] -ffreestanding -nostdlib
- [x] rt mem* functions
- [x] CBMC harnesses for rt
- [x] Panic handler attribute
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- CBMC proves rt functions memory-safe and correct
- Freestanding object builds
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: rt mem* functions meet their spec (CBMC)

## Outcome

Done 2026-11-24. **CBMC proves the freestanding runtime memory-safe and correct** (RT-001, RT-002, level Bounded). `memcpy`, `memmove` at every overlap, `memset` and `memcmp` meet their C11 meaning for every length up to 6 and every content, with bounds, pointer, overflow and unwinding assertions (`cbmc/rt-mem.ktest`). Every panic entry calls the handler once and never returns (`cbmc/rt-panic.ktest`). A planted bug per harness is found (`cbmc/rt-must_fail.ktest`).

- **Freestanding objects build** for `freestanding-x86_64` (gcc, clang) and `freestanding-riscv64` (clang), needing no outside symbol (`run/freestanding.ktest`).
  - With keel.toml's `linker_script` and `boot` the build is a static ELF, entered at the boot code, with no SSE register (`run/freestanding-elf.ktest`).
  - **A riscv64 kernel boots on qemu's virt machine** and prints over its UART. Under `--paranoid` a failed bounds check reaches its `@panic_handler` (`tests/boot/`).
- **`@panic_handler`** is one exec `fn(msg: str, at: str)`. A panic calls it, then the runtime halts, and a second panic halts at once.
- **C0003**, new: `fn main()`, `std.io` and the program's own `Vec`/`Box` locals in a freestanding program, at their first place.
- **`keel new --target freestanding-*`** writes an exported `kmain` and a handler. `keel run` and `keel test` refuse freestanding targets.
- **CI** installs cbmc and qemu-system-misc. Under `KEEL_CI=1` they are required, qemu on Linux only.
- **BUG-0053** fixed: `keel run` refusing a build option suggested that same option.
- **44 mutants:** 42 caught, 2 equivalent (B4, G5; see the DEVLOG).
- **Not done here:** `std.mmio` (KEEL-085); a heap on freestanding targets; `std.str` for a handler to read its message (W6).
