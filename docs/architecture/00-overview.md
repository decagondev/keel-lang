---
title: Architecture Overview
section: architecture
summary: The whole compiler on one page, including context, pipeline, modules, IRs and the trusted base.
---

# Architecture Overview

The Keel toolchain is one C++20 binary, `keel`, built from small single-purpose libraries. Source goes through a classic front end, gets proven by an SMT solver, has its proof-only code removed, and is emitted as C11 that the system C compiler turns into a native binary.

## 1. System context

```mermaid
flowchart LR
    dev["Developer or AI agent"] -->|"writes .kl source, laws"| keel["keel toolchain"]
    editor["Editor (LSP client)"] <-->|"keel lsp"| keel
    keel -->|"SMT queries"| z3["Z3 / cvc5"]
    keel -->|"C11 source"| cc["System C compiler (clang / gcc)"]
    cc --> bin["Native binary, library or kernel image"]
    keel -->|"human or JSON diagnostics"| dev
    ci["CI"] -->|"keel check / prove / test"| keel
    qemu["QEMU / hardware"] --> bin
```

## 2. The pipeline

```mermaid
flowchart TD
    src["Source files (.kl)"] --> lex["Lexer"]
    lex -->|"tokens"| parse["Parser"]
    parse -->|"AST"| resolve["Name resolver"]
    resolve -->|"resolved AST + module graph"| types["Type checker"]
    types -->|"HIR (typed, desugared)"| own["Ownership checker"]
    own -->|"HIR + move/borrow facts"| vc["VC generator"]
    vc -->|"proof obligations"| proof["Proof engine"]
    proof <-->|"SMT-LIB / API"| solver["ISolver: Z3"]
    proof -->|"all proven"| erase["Ghost eraser"]
    erase -->|"exec-only HIR"| cgen["C backend"]
    cgen -->|"C11"| cc["cc"]
    cc --> out["binary"]
    proof -->|"failures + counterexamples"| diag["Diagnostics"]
    types --> diag
    own --> diag
    parse --> diag
    lex --> diag
```

Every stage reports problems through `DiagSink` and keeps going where it safely can, so one run reports many errors. A stage that receives invalid input from the previous stage does not run. This is the "error barrier" between front end, proof and codegen.

## 3. Libraries and dependencies

```mermaid
flowchart BT
    support["support: arena, symbols, spans, Result"]
    diag["diag: DiagSink, codes, renderers"]
    lex["lex"]
    ast["ast"]
    parse["parse"]
    resolve["resolve"]
    hir["hir"]
    types["types"]
    own["own"]
    logic["logic: formula IR"]
    vc["vc"]
    smt["smt: ISolver, Z3Solver, SmtLibWriter"]
    proof["proof: scheduler, cache, cex"]
    erase["erase"]
    cgen["cgen"]
    fmt["fmt"]
    doc["doc: API pages"]
    lsp["lsp"]
    driver["driver: CLI, keel.toml, composition root"]

    diag --> support
    lex --> diag
    ast --> support
    parse --> lex
    parse --> ast
    resolve --> ast
    resolve --> diag
    hir --> ast
    types --> resolve
    types --> hir
    own --> hir
    own --> diag
    logic --> support
    vc --> hir
    vc --> logic
    smt --> logic
    proof --> vc
    proof --> smt
    proof --> diag
    erase --> hir
    cgen --> hir
    fmt --> parse
    doc --> fmt
    lsp --> driver
    driver --> proof
    driver --> cgen
    driver --> erase
    driver --> own
    driver --> types
    driver --> fmt
    driver --> doc
```

Rules, all enforced by the build (KEEL-001):

- **The diagram is the build's dependency table.** Every arrow above appears once in `cmake/KeelLayers.cmake`, and the two change together in the same PR. A library may link any library **reachable** from it in this graph, and nothing else. `keel_add_library()` fails at configure time otherwise.
- Arrows point **down** toward `support`. No cycles. `KEEL_LAYER_ORDER` lists libraries bottom to top, and every edge must point to an earlier entry, which proves the graph is acyclic (law LAYER-001).
- **A stage never includes a later stage's headers.** Each library exposes exactly one include directory (`compiler/<lib>/include`). It reaches only the libraries that link it, so an upward `#include` fails to compile (law LAYER-002).
- Dependencies are `PRIVATE` unless the library's public header includes the dependency's header (`PUBLIC_DEPS`). Implementation details therefore do not leak upward.
- Only `driver` (and `lsp`, which reuses it) may name concrete implementations such as `Z3Solver` or `CBackend`. Everything else depends on interfaces (P10, dependency inversion).
- `smt` knows nothing about Keel. It speaks the `logic` formula IR. This lets the solver layer be tested and swapped on its own.

## 4. Intermediate representations

```mermaid
flowchart LR
    T["Tokens: flat vector, spans"] --> A["AST: syntax tree, faithful to source"]
    A --> H["HIR: typed, names resolved, sugar removed, ghost marked"]
    H --> K["KIR: control-flow graph for ownership dataflow"]
    H --> L["Logic IR: formulas, sorts, quantifiers"]
    L --> S["SMT-LIB / Z3 AST"]
    H --> C["C AST: minimal C11 tree, printed"]
```

| IR | Owner | Purpose | Lifetime |
|---|---|---|---|
| Tokens | `lex` | Stream with spans and trivia flags | Per file |
| AST | `ast` | Exact syntax, used by `fmt`, `lsp` and diagnostics | Per module, arena |
| HIR | `hir` | Typed tree: every expression has a `TypeId`, every name a `DefId`, `for` desugared to `while` | Per crate, arena |
| KIR | `own` | Basic blocks plus places, used for liveness, moves and borrows | Per function, transient |
| Logic IR | `logic` | Solver-agnostic formulas | Per obligation, transient |
| C AST | `cgen` | Structured C that can be printed | Per module, transient |

Why both HIR and KIR? Verification-condition generation works best on **structured** code (loops with invariants), while ownership analysis works best on a **control-flow graph**. Keeping HIR as the hub and deriving KIR only for ownership keeps each analysis simple (P3).

## 5. Repository layout

```mermaid
flowchart TD
    root["keel/"] --> compiler["compiler/: C++20 sources, one dir per library"]
    root --> std["std/: standard library written in Keel"]
    root --> rt["rt/: freestanding C runtime shim, CBMC-verified"]
    root --> tests["tests/: smoke, regress, unit, prop, fuzz, proofs"]
    root --> manual["manual/: man pages, the spec"]
    root --> docs["docs/: design, architecture, ADRs, PRD"]
    root --> living["living/: devlog, bugs, risks, ledger"]
    root --> epics["epics/: epics, tickets, subtasks"]
    root --> examples["examples/: runnable programs"]
    root --> cmake["cmake/: build modules and the layer table"]
    root --> tools["tools/: site builder, scripts"]
    root --> site["site/: generated HTML docs"]
```

## 6. A `keel build` from start to finish

```mermaid
sequenceDiagram
    participant U as User
    participant D as Driver
    participant F as Front end
    participant P as Proof engine
    participant Z as Z3
    participant B as C backend
    participant C as cc
    U->>D: keel build
    D->>D: read keel.toml, find modules
    D->>F: lex, parse, resolve, typecheck, ownership
    F-->>D: HIR or diagnostics
    D->>P: prove(HIR)
    loop each obligation (parallel, cached)
        P->>P: cache lookup by hash
        P->>Z: check(not goal)
        Z-->>P: unsat / sat + model / unknown
    end
    P-->>D: all proven, or failures with counterexamples
    D->>B: erase ghost, emit C
    B-->>D: .c and .h files
    D->>C: cc -std=c11 -O2 ...
    C-->>U: ./app
```

## 7. Concurrency inside the compiler

The front end is single-threaded per crate. It is fast and simpler to reason about. **The proof engine is the parallel part**: obligations are independent, so a thread pool runs one solver context per worker. Results are deterministic because diagnostics are sorted by span before printing.

## 8. Trusted computing base

What must be correct for "it compiled, so the laws hold" to be true:

```mermaid
flowchart LR
    subgraph TCB["Trusted computing base"]
        vcgen["VC generator"]
        enc["Logic encoding"]
        z3t["Z3"]
        cg["C backend"]
        ccc["C compiler"]
        rtt["rt/ shim"]
        tr["User trusted code"]
    end
    subgraph Untrusted["Not trusted (bugs only cause rejections)"]
        lexu["Lexer / parser"]
        fmtu["fmt, lsp, doc"]
        cache["Proof cache (keyed by content hash)"]
    end
```

Mitigations for each TCB component are tracked in `living/RISKS.md`. They include a second solver (cvc5) cross-check, differential testing of the C backend, CBMC on `rt/`, and the long-term goal of proving the VC generator in Keel itself after self-hosting.

## 9. Architecture documents

| # | Document | Covers |
|---|---|---|
| 01 | [Support and diagnostics](01-support-and-diagnostics.md) | Arenas, symbols, spans, `Result`, `DiagSink`, codes |
| 02 | [Lexer](02-lexer.md) | Tokens, newline rule, state machine |
| 03 | [Parser and AST](03-parser-and-ast.md) | Recursive descent with Pratt expressions, recovery, AST nodes |
| 04 | [Name resolution](04-resolver.md) | Modules, scopes, `use`, `DefId` |
| 05 | [Type checker and HIR](05-type-checker.md) | Types, inference, refinements, ghost/exec modes |
| 06 | [Ownership](06-ownership.md) | Moves, borrows, KIR, drop |
| 07 | [Verification conditions](07-verification.md) | WP calculus, encoding, loops, calls, `&mut` |
| 08 | [Proof engine and solvers](08-proof-engine.md) | `ISolver`, scheduling, cache, counterexamples, stability |
| 09 | [Erasure and code generation](09-codegen.md) | Ghost erasure, C emission, `cc` invocation |
| 10 | [Driver, CLI and projects](10-driver.md) | Commands, `keel.toml`, composition root |
| 11 | [Runtime and std library](11-runtime-and-std.md) | `rt/`, freestanding, std layering |
| 12 | [Tooling](12-tooling.md) | fmt, doc, LSP, JSON diagnostics, agent loop |
| 13 | [Bootstrap and self-hosting](13-bootstrap.md) | Stages 0 to 2, seed C |
| 14 | [Systems layer](14-systems-layer.md) | trusted, asm, MMIO, layout, freestanding, boot |
