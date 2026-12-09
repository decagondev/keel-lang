---
title: "E10: Self-Hosting"
section: epics
summary: "Rewrite the compiler in Keel, reach a fixed point, retire C++, and begin proving the compiler itself."
---

# E10: Self-Hosting

**Goal:** Rewrite the compiler in Keel, reach a fixed point, retire C++, and begin proving the compiler itself.

## User stories

- **US-10.1**: As a maintainer, I want the compiler written in Keel, so that we dogfood the language every day.
- **US-10.2**: As a packager, I want a C bootstrap seed, so that Keel builds anywhere with just cc and Z3.
- **US-10.3**: As an user, I want laws proven about the compiler, so that the trusted base keeps shrinking.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-110](KEEL-110-self-hosting-gap-audit.md) | Self-hosting gap audit | W7 | S7.1 | KEEL-095, KEEL-093 |
| [KEEL-111](KEEL-111-port-lexer-to-keel.md) | Port lexer to Keel | W7 | S7.1 | KEEL-110 |
| [KEEL-112](KEEL-112-port-parser-to-keel.md) | Port parser to Keel | W7 | S7.2 | KEEL-111 |
| [KEEL-113](KEEL-113-port-resolver.md) | Port the resolver | W7 | S7.2 | KEEL-112, KEEL-128, KEEL-132 |
| [KEEL-136](KEEL-136-port-type-checker.md) | Port the type checker | W7 | S7.2 | KEEL-113 |
| [KEEL-138](KEEL-138-port-lowering-to-hir.md) | Port lowering to HIR | W7 | S7.2 | KEEL-136 |
| [KEEL-137](KEEL-137-port-ownership-checks.md) | Port the ownership checks | W7 | S7.2 | KEEL-138 |
| [KEEL-114](KEEL-114-port-vc-gen-and-z3-ffi.md) | Port VC gen and Z3 FFI | W7 | S7.3 | KEEL-137, KEEL-131 |
| [KEEL-115](KEEL-115-port-c-backend-and-driver-reach-fixed-point.md) | Port C backend and driver; reach fixed point | W7 | S7.3 | KEEL-114, KEEL-127, KEEL-130 |
| [KEEL-116](KEEL-116-bootstrap-seed-and-c-retirement.md) | Bootstrap seed and C++ retirement | W7 | S7.4 | KEEL-115 |
| [KEEL-117](KEEL-117-prove-lexer-laws-in-keel.md) | Prove lexer laws in Keel | W7 | S7.4 | KEEL-111 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_110["KEEL-110: Self-hosting gap audit"]
    KEEL_111["KEEL-111: Port lexer to Keel"]
    KEEL_112["KEEL-112: Port parser to Keel"]
    KEEL_113["KEEL-113: Port the resolver"]
    KEEL_136["KEEL-136: Port the type checker"]
    KEEL_138["KEEL-138: Port lowering to HIR"]
    KEEL_137["KEEL-137: Port the ownership checks"]
    KEEL_114["KEEL-114: Port VC gen and Z3 FFI"]
    KEEL_115["KEEL-115: Port C backend and driver; reach f"]
    KEEL_116["KEEL-116: Bootstrap seed and C++ retirement"]
    KEEL_117["KEEL-117: Prove lexer laws in Keel"]
    KEEL_095(["KEEL-095"]) -.-> KEEL_110
    KEEL_093(["KEEL-093"]) -.-> KEEL_110
    KEEL_110 --> KEEL_111
    KEEL_111 --> KEEL_112
    KEEL_112 --> KEEL_113
    KEEL_113 --> KEEL_136
    KEEL_136 --> KEEL_138
    KEEL_138 --> KEEL_137
    KEEL_137 --> KEEL_114
    KEEL_114 --> KEEL_115
    KEEL_115 --> KEEL_116
    KEEL_111 --> KEEL_117
    KEEL_128(["KEEL-128"]) -.-> KEEL_113
    KEEL_132(["KEEL-132"]) -.-> KEEL_113
    KEEL_131(["KEEL-131"]) -.-> KEEL_114
    KEEL_127(["KEEL-127"]) -.-> KEEL_115
    KEEL_130(["KEEL-130"]) -.-> KEEL_115
```
