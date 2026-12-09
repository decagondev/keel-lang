---
title: "KEEL-085: std.mmio: Reg<T>"
section: tickets
summary: "Volatile register wrapper; only read/write are trusted."
---

# KEEL-085: std.mmio: Reg<T>

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.3 Freestanding |
| Story | US-07.1: as an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels |
| Depends on | [KEEL-084](KEEL-084-freestanding-target-cbmc-verified-rt.md) |
| Status | Done |

## Summary

Volatile register wrapper; only read/write are trusted.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.mmio(3)](../../manual/std.mmio.3.md)

## Subtasks

- [x] Manual first: std.mmio(3)
- [x] Reg<T> with read/write
- [x] UART example driver
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- UART example compiles; ≤ 50 trusted lines
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-24. **The UART example compiles, proves and prints on qemu,** with no trusted code of its own. std.mmio's trusted code is 45 lines, the C cgen writes and its contracts, held to 50 by `regress/cgen/mmio-budget.ktest`.

- **`Reg<T>`** is a register of `u8`, `u16`, `u32` or `u64`, laid out as its type. `read` and `write` are each one volatile access, two reads staying two loads at -O2 with gcc and clang (`regress/cgen/mmio-volatile.ktest`).
- **`mmio.at(addr)`** gives a `@repr(C)` register block at a device address proven non-zero and aligned. A block with no C layout is T0001 at the program's own call.
- **In proofs,** a read is a value nothing is known about, and a write changes nothing seen (`proofs/must_fail/mmio.kl`).
- **examples/uart.kl** is a proven 16550 driver. `boot/riscv64-virt-uart.ktest` prints with it on qemu virt.
- **Language:** `size_of` and `align_of` may ask of a type parameter, checked per instance (keel-layout(7)).
- **21 mutants:** 20 caught, 1 equivalent (H2; see the DEVLOG).
- **Not done here:** `@may_diverge` for unbounded polling; a memory barrier helper (inline asm does it); `keel audit`'s count of `at` calls (KEEL-087).
