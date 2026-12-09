---
title: "KEEL-082: Inline assembly"
section: tickets
summary: "asm(...) expressions with operands and clobbers, trusted only."
---

# KEEL-082: Inline assembly

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.2 Hardware control |
| Story | US-07.1: as an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels |
| Depends on | [KEEL-080](KEEL-080-trusted-fn-trusted-blocks-assume-raw-pointers.md) |
| Status | Done |

## Summary

asm(...) expressions with operands and clobbers, trusted only.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-trusted(7)](../../manual/keel-trusted.7.md)

## Subtasks

- [x] Syntax and typing
- [x] Codegen to __asm__ volatile
- [x] x86_64 and riscv64 examples
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- cli/sti/hlt example compiles for freestanding
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-23. **The cli/sti/hlt example compiles freestanding.** keel-trusted(7)'s kernel example (outb, sti, cli, hlt) is emitted with `keel build --emit c` and compiled with `-ffreestanding -Werror -pedantic` by gcc and clang. A riscv64 one (wfi, rdcycle, ecall with `a0`/`a7`) compiles with clang `--target=riscv64-unknown-elf`. Each instruction is in the compiler's assembly (`run/asm-freestanding.ktest`). The bootable image comes with `--target freestanding-*` (KEEL-084).

- **`asm(template, operands...)`:**
  - It is trusted-only and of type `()`.
  - Operands are `in`/`out`/`inout` with `(reg)` or a named register, and `clobber`.
  - `{n}`/`{}` placeholders refer to operands, `{{`/`}}` are braces, and every other `%` reaches the assembler as written.
- **C:**
  - `__asm__ volatile`. Named registers become register variables declared just before the asm.
  - Operands are renumbered to GNU's outputs-first order, and outputs are copied back to their places.
  - `keel_rt.h` includes `<stdlib.h>` only when hosted.
- **Proof:** outputs are unknown after an asm. **Ownership:** a new KIR `Asm` rvalue.
- **Decided with the project lead:**
  - `{}` placeholders;
  - register variables for named registers;
  - opt-in `clobber("memory")`;
  - acceptance by compiling the emitted C freestanding.
- **Tests:**
  - `run/asm.kl` (the host matrix: inout, named registers, field, element and `*p` outputs, a memory clobber);
  - `run/asm-freestanding.ktest`;
  - `proofs/must_pass/asm.kl` and `proofs/must_fail/asm-soundness.kl` (5 traps);
  - `regress/types/data/asm.kl` (20 refusals), `asm-messages.ktest` and `regress/parse/asm-syntax.kl`;
  - goldens `regress/kir/asm.ktest` and `regress/cgen/asm.ktest`;
  - unit tests for `split_asm`, the validator and fmt.
  - Mutation testing: 26 mutants, all caught.
- **Ledger:** ASM-001 to ASM-004.
- **Not done here:** an architecture check of templates (an x86_64 instruction in a riscv64 build is the assembler's error), and asm `goto` or labels.
