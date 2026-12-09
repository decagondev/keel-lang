---
title: "E03: Semantic Analysis"
section: epics
summary: "Resolve names, check types and modes, and produce a validated HIR that later stages can trust."
---

# E03: Semantic Analysis

**Goal:** Resolve names, check types and modes, and produce a validated HIR that later stages can trust.

## User stories

- **US-03.1**: As a Keel programmer, I want type errors that say what was expected and what was found, so that I understand mistakes immediately.
- **US-03.2**: As a Keel programmer, I want spec arithmetic to be mathematical, so that my contracts read like maths.
- **US-03.3**: As a library author, I want generics and traits with laws, so that I can write verified reusable code.
- **US-03.4**: As a Keel programmer, I want modules with explicit imports, so that I always know where a name comes from.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-020](KEEL-020-resolver-scopes-and-defids-single-module.md) | Resolver: scopes and DefIds (single module) | W1 | S1.2 | KEEL-012 |
| [KEEL-021](KEEL-021-type-checker-core.md) | Type checker core | W1 | S1.2 | KEEL-020 |
| [KEEL-023](KEEL-023-hir-and-hir-validator.md) | HIR and HIR validator | W1 | S1.2 | KEEL-021 |
| [KEEL-022](KEEL-022-modes-exec-vs-spec-mathematical-arithmetic-in-sp.md) | Modes: exec vs spec, mathematical arithmetic in specs | W1 | S1.3 | KEEL-021 |
| [KEEL-024](KEEL-024-types-arrays-slices-ranges-for-desugaring.md) | Types: arrays, slices, ranges, for-desugaring | W2 | S2.1 | KEEL-016, KEEL-023 |
| [KEEL-026](KEEL-026-types-structs-enums-match-refinements.md) | Types: structs, enums, match, refinements | W3 | S3.1 | KEEL-017, KEEL-024 |
| [KEEL-025](KEEL-025-modules-use-pub-multi-file-prelude.md) | Modules: use, pub, multi-file, prelude | W3 | S3.3 | KEEL-020, KEEL-055 |
| [KEEL-027](KEEL-027-generics-and-monomorphization.md) | Generics and monomorphization | W4 | S4.3 | KEEL-026 |
| [KEEL-028](KEEL-028-traits-with-laws.md) | Traits with laws | W4 | S4.3 | KEEL-027, KEEL-041 |
| [KEEL-125](KEEL-125-const-generic-parameters.md) | Const generic parameters | W5 | S5.2 | KEEL-027 |
| [KEEL-129](KEEL-129-recursive-types-through-box-and-vec.md) | Recursive types through Box and Vec | W7 | S7.4 | KEEL-110 |
| [KEEL-131](KEEL-131-function-types.md) | Function types | W7 | S7.3 | KEEL-110 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_020["KEEL-020: Resolver: scopes and DefIds (singl"]
    KEEL_021["KEEL-021: Type checker core"]
    KEEL_023["KEEL-023: HIR and HIR validator"]
    KEEL_022["KEEL-022: Modes: exec vs spec, mathematical "]
    KEEL_024["KEEL-024: Types: arrays, slices, ranges, for"]
    KEEL_026["KEEL-026: Types: structs, enums, match, refi"]
    KEEL_025["KEEL-025: Modules: use, pub, multi-file, pre"]
    KEEL_027["KEEL-027: Generics and monomorphization"]
    KEEL_028["KEEL-028: Traits with laws"]
    KEEL_125["KEEL-125: Const generic parameters"]
    KEEL_012(["KEEL-012"]) -.-> KEEL_020
    KEEL_020 --> KEEL_021
    KEEL_021 --> KEEL_023
    KEEL_021 --> KEEL_022
    KEEL_016(["KEEL-016"]) -.-> KEEL_024
    KEEL_023 --> KEEL_024
    KEEL_017(["KEEL-017"]) -.-> KEEL_026
    KEEL_024 --> KEEL_026
    KEEL_020 --> KEEL_025
    KEEL_055(["KEEL-055"]) -.-> KEEL_025
    KEEL_026 --> KEEL_027
    KEEL_027 --> KEEL_028
    KEEL_041(["KEEL-041"]) -.-> KEEL_028
    KEEL_027 --> KEEL_125
    KEEL_129["KEEL-129: Recursive types through Box and "]
    KEEL_131["KEEL-131: Function types"]
```
