---
title: "KEEL-086: Bootable hello kernel in QEMU"
section: tickets
summary: "examples/kernel/hello: multiboot2 x86_64, prints over serial, CI runs it in QEMU."
---

# KEEL-086: Bootable hello kernel in QEMU

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.4 Boot |
| Story | US-07.3: as an OS engineer, I want a freestanding target and a bootable example, so that I can start a kernel today |
| Depends on | [KEEL-085](KEEL-085-std-mmio-reg-t.md), [KEEL-082](KEEL-082-inline-assembly.md) |
| Status | Done |

## Summary

examples/kernel/hello: multiboot2 x86_64, prints over serial, CI runs it in QEMU.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-examples(7)](../../manual/keel-examples.7.md)

## Subtasks

- [x] Linker script and boot stub (asm)
- [x] Serial driver in Keel
- [x] Makefile/keel.toml target
- [x] CI lane with QEMU and timeout
- [x] Tutorial section in manual
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- CI shows `hello from keel` from QEMU serial
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-24. **CI shows `hello from keel` from QEMU's serial port:** `tools/ci/lane.sh boot` prints it in the Linux jobs' log and fails unless it is there and QEMU's status is 33.

- **Multiboot 1, not multiboot2,** decided with the project lead. QEMU's `-kernel` loads the ELF `keel build` makes, given the header's address fields; multiboot2 would need GRUB and an ISO.
- **examples/kernel/hello:** `boot.S` enters long mode and calls `kmain`, and `link.ld` puts the image at 1 MiB. The driver is proven over two trusted one-line functions, `outb` and `inb`.
- **Tests:** `boot/x86_64-hello.ktest` (gcc, clang) and `boot/x86_64-hello-panic.ktest` (status 35 after a panic). `proofs/examples.ktest` proves the kernel on every runner.
- **Tutorial:** keel-examples(7) TUTORIAL: A BOOTABLE KERNEL.
- **13 kernel mutants:** 12 caught, K4 equivalent (see the DEVLOG).
