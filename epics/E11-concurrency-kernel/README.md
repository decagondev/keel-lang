---
title: "E11: Concurrency, Effects and Kernel"
section: epics
summary: "Extend proofs to interrupts and shared state, and demonstrate with a verified toy microkernel."
---

# E11: Concurrency, Effects and Kernel

**Goal:** Extend proofs to interrupts and shared state, and demonstrate with a verified toy microkernel.

## User stories

- **US-11.1**: As an OS engineer, I want interrupt handlers that cannot block or allocate, so that a whole class of kernel bugs is a compile error.
- **US-11.2**: As an OS engineer, I want locks and atomics usable in proofs, so that concurrent kernel code is verified.
- **US-11.3**: As an evaluator, I want a verified microkernel example, so that I can see Keel's promise delivered end to end.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-120](KEEL-120-effect-annotations.md) | Effect annotations | W8 | S8.1 | KEEL-087 |
| [KEEL-121](KEEL-121-atomics.md) | Atomics | W8 | S8.2 | KEEL-120 |
| [KEEL-122](KEEL-122-spinlock-with-ghost-ownership-tokens.md) | SpinLock with ghost ownership tokens | W8 | S8.2 | KEEL-121 |
| [KEEL-123](KEEL-123-interrupt-rules.md) | Interrupt rules | W8 | S8.3 | KEEL-120 |
| [KEEL-124](KEEL-124-toy-microkernel.md) | Toy microkernel | W8 | S8.4 | KEEL-122, KEEL-123, KEEL-086 |
| [KEEL-133](KEEL-133-threads-and-a-clock-for-hosted-programs.md) | Threads and a clock for hosted programs | W7 | S7.4 | KEEL-110, KEEL-121 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_120["KEEL-120: Effect annotations"]
    KEEL_121["KEEL-121: Atomics"]
    KEEL_122["KEEL-122: SpinLock with ghost ownership toke"]
    KEEL_123["KEEL-123: Interrupt rules"]
    KEEL_124["KEEL-124: Toy microkernel"]
    KEEL_087(["KEEL-087"]) -.-> KEEL_120
    KEEL_120 --> KEEL_121
    KEEL_121 --> KEEL_122
    KEEL_120 --> KEEL_123
    KEEL_122 --> KEEL_124
    KEEL_123 --> KEEL_124
    KEEL_086(["KEEL-086"]) -.-> KEEL_124
    KEEL_133["KEEL-133: Threads and a clock for hosted p"]
    KEEL_121 --> KEEL_133
```
