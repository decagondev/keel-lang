---
title: "E07: Systems Layer"
section: epics
summary: "Let Keel touch real hardware through a small, audited, trusted boundary and boot on bare metal."
---

# E07: Systems Layer

**Goal:** Let Keel touch real hardware through a small, audited, trusted boundary and boot on bare metal.

## User stories

- **US-07.1**: As an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels.
- **US-07.2**: As an auditor, I want a report of everything trusted, so that I know exactly what to review.
- **US-07.3**: As an OS engineer, I want a freestanding target and a bootable example, so that I can start a kernel today.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-080](KEEL-080-trusted-fn-trusted-blocks-assume-raw-pointers.md) | trusted fn, trusted blocks, assume, raw pointers | W5 | S5.1 | KEEL-042 |
| [KEEL-081](KEEL-081-extern-c-ffi.md) | extern "C" FFI | W5 | S5.1 | KEEL-080 |
| [KEEL-082](KEEL-082-inline-assembly.md) | Inline assembly | W5 | S5.2 | KEEL-080 |
| [KEEL-083](KEEL-083-layout-attributes.md) | Layout attributes | W5 | S5.2 | KEEL-057 |
| [KEEL-088](KEEL-088-bitvector-proof-mode.md) | @bitvector proof mode | W5 | S5.2 | KEEL-037 |
| [KEEL-084](KEEL-084-freestanding-target-cbmc-verified-rt.md) | Freestanding target, CBMC-verified rt | W5 | S5.3 | KEEL-081, KEEL-083 |
| [KEEL-085](KEEL-085-std-mmio-reg-t.md) | std.mmio: Reg<T> | W5 | S5.3 | KEEL-084 |
| [KEEL-086](KEEL-086-bootable-hello-kernel-in-qemu.md) | Bootable hello kernel in QEMU | W5 | S5.4 | KEEL-085, KEEL-082 |
| [KEEL-087](KEEL-087-keel-audit.md) | keel audit | W5 | S5.4 | KEEL-080 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_080["KEEL-080: trusted fn, trusted blocks, assume"]
    KEEL_081["KEEL-081: extern C FFI"]
    KEEL_082["KEEL-082: Inline assembly"]
    KEEL_083["KEEL-083: Layout attributes"]
    KEEL_088["KEEL-088: @bitvector proof mode"]
    KEEL_084["KEEL-084: Freestanding target, CBMC-verified"]
    KEEL_085["KEEL-085: std.mmio: Reg<T>"]
    KEEL_086["KEEL-086: Bootable hello kernel in QEMU"]
    KEEL_087["KEEL-087: keel audit"]
    KEEL_042(["KEEL-042"]) -.-> KEEL_080
    KEEL_080 --> KEEL_081
    KEEL_080 --> KEEL_082
    KEEL_057(["KEEL-057"]) -.-> KEEL_083
    KEEL_037(["KEEL-037"]) -.-> KEEL_088
    KEEL_081 --> KEEL_084
    KEEL_083 --> KEEL_084
    KEEL_084 --> KEEL_085
    KEEL_085 --> KEEL_086
    KEEL_082 --> KEEL_086
    KEEL_080 --> KEEL_087
```
