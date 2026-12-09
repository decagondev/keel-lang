---
title: "E06: Ownership and Memory"
section: epics
summary: "Memory safety without GC, using moves and second-class borrows, so verification can treat memory as values."
---

# E06: Ownership and Memory

**Goal:** Memory safety without GC, using moves and second-class borrows, so verification can treat memory as values.

## User stories

- **US-06.1**: As a Keel programmer, I want use-after-move and aliasing errors at compile time, so that memory bugs never reach run time.
- **US-06.2**: As a Keel programmer, I want no lifetime annotations, so that ownership stays simple.
- **US-06.3**: As a Keel programmer, I want heap collections with explicit allocators, so that I control memory in kernels and tools alike.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-070](KEEL-070-kir-lowering.md) | KIR lowering | W4 | S4.1 | KEEL-023 |
| [KEEL-071](KEEL-071-init-and-move-analysis.md) | Init and move analysis | W4 | S4.1 | KEEL-070 |
| [KEEL-072](KEEL-072-borrow-checking-with-second-class-references.md) | Borrow checking with second-class references | W4 | S4.1 | KEEL-071 |
| [KEEL-075](KEEL-075-independent-ownership-validator.md) | Independent ownership validator | W4 | S4.1 | KEEL-072 |
| [KEEL-073](KEEL-073-drop-elaboration.md) | Drop elaboration | W4 | S4.2 | KEEL-072 |
| [KEEL-074](KEEL-074-alloc-box-vec.md) | Alloc, Box, Vec | W4 | S4.2 | KEEL-073, KEEL-027 |
| [KEEL-135](KEEL-135-reference-bindings-in-patterns.md) | Reference bindings in patterns | W7 | S7.2 | KEEL-072, KEEL-132 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_070["KEEL-070: KIR lowering"]
    KEEL_071["KEEL-071: Init and move analysis"]
    KEEL_072["KEEL-072: Borrow checking with second-class "]
    KEEL_075["KEEL-075: Independent ownership validator"]
    KEEL_073["KEEL-073: Drop elaboration"]
    KEEL_074["KEEL-074: Alloc, Box, Vec"]
    KEEL_135["KEEL-135: Reference bindings in patterns"]
    KEEL_023(["KEEL-023"]) -.-> KEEL_070
    KEEL_070 --> KEEL_071
    KEEL_071 --> KEEL_072
    KEEL_072 --> KEEL_075
    KEEL_072 --> KEEL_073
    KEEL_073 --> KEEL_074
    KEEL_027(["KEEL-027"]) -.-> KEEL_074
    KEEL_072 --> KEEL_135
    KEEL_132(["KEEL-132"]) -.-> KEEL_135
```
