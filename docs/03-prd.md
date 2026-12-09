---
title: Product Requirements Document
section: design
summary: What we will build, for whom, in what order, with epics, user stories, slices and waves.
---

# Keel: Product Requirements Document

| | |
|---|---|
| **Version** | 0.1 (design baseline) |
| **Date** | 2026-11-17 |
| **Owner** | Project lead |
| **Status** | Approved for Wave 0 |
| **Related** | [Problem Statement](00-problem-statement.md) · [Principles](01-principles.md) · [Architecture](architecture/00-overview.md) · [Testing Strategy](04-testing-strategy.md) · [Epics](../epics/README.md) |

## 1. Summary

Keel is a proof-carrying systems programming language. Developers (and AI agents) write ordinary low-level code together with contracts and laws. The compiler proves them with an SMT solver, erases them, and emits fast, UB-free C. The first compiler is written in C++20, and proofs are integrated in **Wave 1**, the first slice that produces a binary. The compiler becomes self-hosting in Wave 7.

## 2. Problem

See the [Problem Statement](00-problem-statement.md). In one line: systems code needs guarantees that tests cannot give and current verifiers make too expensive.

## 3. Goals and non-goals

Goals G1–G7 and the non-goals are defined in the [Problem Statement](00-problem-statement.md#5-goals). The PRD adds this **prioritization rule**: when schedule pressure forces a cut, cut features before cutting soundness, proof speed or docs.

## 4. Personas

| Persona | Primary jobs | Most important features |
|---|---|---|
| Sam, systems developer | CLI tools, daemons, libraries | `keel run`, std, contracts, fast proofs |
| Oksana, OS engineer | Drivers, kernels, firmware | trusted layer, freestanding, MMIO, layout, effects |
| Ada, AI agent | Write code + proofs in a loop | JSON diagnostics, counterexamples, `--explain`, agent guide |
| Rui, auditor | Decide whether to trust code | `keel audit`, laws, small trusted base |
| Lin, contributor | Extend the language | Modular C++, manual-first, living docs, tickets |

## 5. Functional requirements

| ID | Requirement | Wave | Epic |
|---|---|---|---|
| FR-01 | Parse the full Keel grammar defined in `keel-syntax(7)` with one diagnostic per syntax error | W1–W3 | E02 |
| FR-02 | Static types with local inference, no implicit conversions | W1 | E03 |
| FR-03 | `requires`/`ensures` proven modularly by SMT | W1 | E04 |
| FR-04 | Absence of overflow, division by zero, out-of-bounds and bad casts proven in all non-trusted code | W1–W2 | E04 |
| FR-05 | Counterexamples in source terms for every failed obligation | W1 | E04 |
| FR-06 | Loops with invariants and termination measures. Automatic for `for` | W2 | E04 |
| FR-07 | Structs, enums, `match`, struct invariants, refinement types | W3 | E03/E04 |
| FR-08 | `spec fn`, `law`, `lemma`, ghost code, opacity and `reveal` | W3 | E04 |
| FR-09 | Ownership with moves, second-class borrows and drops. No lifetime annotations | W4 | E06 |
| FR-10 | Generics and traits with laws | W4 | E03 |
| FR-11 | `trusted` code, raw pointers, `extern "C"`, inline asm, layout attributes | W5 | E07 |
| FR-12 | Freestanding targets. A kernel boots in QEMU | W5 | E07 |
| FR-13 | Emit readable, UB-free C11 with `#line` mapping | W1+ | E05 |
| FR-14 | CLI: new, check, prove, build, run, test, fmt, doc, audit, explain, lsp | W0–W6 | E05/E09 |
| FR-15 | Diagnostics in human, JSON and SARIF form with stable codes | W0–W6 | E01/E09 |
| FR-16 | Proof cache, parallel proving, timings, `--explain`, `--smt-out` | W2 | E04 |
| FR-17 | Fully contracted std library: core, option, result, num, mem, slice, spec, alloc, box, vec, str, map, io, mmio | W1–W6 | E08 |
| FR-18 | Self-hosting compiler with a C bootstrap seed | W7 | E10 |
| FR-19 | Effects, atomics, locks and interrupt rules | W8 | E11 |

## 6. Non-functional requirements

| ID | Requirement | Target | Verified by |
|---|---|---|---|
| NFR-01 Soundness | A green build means every obligation was proven. `unknown` is a failure | Zero known unsoundness bugs open at release | must_fail corpus, mutation testing, cross-solver checks |
| NFR-02 Proof speed | Interactive proof checking | p50 < 1 s/KLOC cold, < 200 ms warm on examples | `--timings` in CI |
| NFR-03 Proof stability | No flaky obligations | 0 across 5 seeds nightly | `--stability 5` |
| NFR-04 Runtime performance | Generated code competitive with C | ≤ 5% slower (W6) | `bench/` |
| NFR-05 Compile speed (front end) | Large files stay snappy | 100 KLOC/s lex+parse+check | benchmark in CI |
| NFR-06 Portability | Linux and macOS hosts. x86_64, aarch64, riscv64 targets | CI matrix | CI |
| NFR-07 Determinism | Same input gives the same output (diagnostics, C, binaries) | Byte-identical | Reproducibility job |
| NFR-08 Learnability | Manual length and onboarding | Core manual ≤ 60 pages. First PR in week 1 | Survey |
| NFR-09 Trusted base | Size of trusted code in std/kernel | < 5% of lines | `keel audit` |
| NFR-10 Modularity | No dependency cycles between libraries. Only `driver` names concrete types | Enforced by CMake | CI build |
| NFR-11 Docs currency | Every user-visible change ships with manual changes | 100% of PRs | DoD checklist |

## 7. Delivery model

- **Manual first** (ADR-0009): the man pages for a slice are written and reviewed before its code.
- **Laws first**: each ticket lists its laws. They are written as tests before the implementation (TDD with properties). They are proofs where the language allows it.
- **Vertical slices**: every slice ends with something demoable from the CLI.
- **Modular, SOLID code**: each ticket stays inside one library where possible. Cross-library changes go through interfaces. See [Engineering Standards](06-engineering-standards.md).
- **Living documents** are updated in the same PR (see [Living Documents](05-living-documents.md)).

```mermaid
flowchart LR
    A["Pick ticket (lowest wave, slice)"] --> B["Write / update man page"]
    B --> C["Review man page"]
    C --> D["Write laws + regress tests (failing)"]
    D --> E["Implement in one library"]
    E --> F["keel prove / ctest green"]
    F --> G["Update DEVLOG, LEDGER, CHANGELOG"]
    G --> H["PR + review"]
    H --> I["Merge, close ticket"]
```

## 8. Epics

| Epic | Goal | Stories | Tickets |
|---|---|---|---|
| [E01 Foundations and Process](../epics/E01-foundations/README.md) | A repository where doing the right thing is the easy thing: reproducible builds, CI, test harnesses, docs pipeline and living documents. | 4 | 9 |
| [E02 Front End: Lexer and Parser](../epics/E02-front-end/README.md) | Turn Keel source into a faithful AST, with excellent errors and proven-by-fuzzing robustness. | 3 | 10 |
| [E03 Semantic Analysis](../epics/E03-semantics/README.md) | Resolve names, check types and modes, and produce a validated HIR that later stages can trust. | 4 | 9 |
| [E04 Verification Engine](../epics/E04-verification/README.md) | Generate sound verification conditions, discharge them quickly and predictably, and explain failures with counterexamples. | 5 | 15 |
| [E05 Code Generation, Driver and Runtime](../epics/E05-backend/README.md) | Turn proven HIR into readable, UB-free C, drive the whole pipeline through a clean CLI, and run the result. | 4 | 12 |
| [E06 Ownership and Memory](../epics/E06-ownership/README.md) | Memory safety without GC, using moves and second-class borrows, so verification can treat memory as values. | 3 | 6 |
| [E07 Systems Layer](../epics/E07-systems/README.md) | Let Keel touch real hardware through a small, audited, trusted boundary and boot on bare metal. | 3 | 9 |
| [E08 Standard Library](../epics/E08-stdlib/README.md) | A small, fully contracted, mostly proven standard library that shows off the language. | 3 | 7 |
| [E09 Developer Tooling](../epics/E09-tooling/README.md) | Make Keel pleasant: formatter, docs, editor support, diagnostics for machines, and first-class agent support. | 4 | 6 |
| [E10 Self-Hosting](../epics/E10-self-hosting/README.md) | Rewrite the compiler in Keel, reach a fixed point, retire C++, and begin proving the compiler itself. | 3 | 8 |
| [E11 Concurrency, Effects and Kernel](../epics/E11-concurrency-kernel/README.md) | Extend proofs to interrupts and shared state, and demonstrate with a verified toy microkernel. | 3 | 5 |

## 9. User stories

### E01: Foundations and Process

- **US-01.1**: As a *language contributor*, I want to clone and build with one command, so that I can start contributing in minutes. Delivered by: KEEL-001
- **US-01.2**: As a *maintainer*, I want CI to run every test lane on every PR, so that regressions never reach main. Delivered by: KEEL-002, KEEL-005, KEEL-009, KEEL-008
- **US-01.3**: As a *contributor*, I want laws for each component expressed as executable properties from day one, so that the move to proofs is mechanical later. Delivered by: KEEL-003, KEEL-006
- **US-01.4**: As an *adopter*, I want a docs site built from the same markdown as the repo, so that the docs are always current. Delivered by: KEEL-007

### E02: Front End: Lexer and Parser

- **US-02.1**: As a *Keel programmer*, I want clear syntax errors that point at the exact token, so that I fix typos instantly. Delivered by: KEEL-010, KEEL-015, KEEL-019
- **US-02.2**: As an *AI agent*, I want a grammar with one obvious way to write each construct, so that my generated code parses first time. Delivered by: KEEL-011, KEEL-012, KEEL-013, KEEL-016, KEEL-017, KEEL-018
- **US-02.3**: As a *tool author*, I want an AST that keeps comments and exact spans, so that fmt and LSP can be built on it. Delivered by: KEEL-014

### E03: Semantic Analysis

- **US-03.1**: As a *Keel programmer*, I want type errors that say what was expected and what was found, so that I understand mistakes immediately. Delivered by: KEEL-020, KEEL-021, KEEL-023, KEEL-024, KEEL-026
- **US-03.2**: As a *Keel programmer*, I want spec arithmetic to be mathematical, so that my contracts read like maths. Delivered by: KEEL-022
- **US-03.3**: As a *library author*, I want generics and traits with laws, so that I can write verified reusable code. Delivered by: KEEL-027, KEEL-028
- **US-03.4**: As a *Keel programmer*, I want modules with explicit imports, so that I always know where a name comes from. Delivered by: KEEL-025

### E04: Verification Engine

- **US-04.1**: As a *Keel programmer*, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold. Delivered by: KEEL-030, KEEL-031, KEEL-032, KEEL-036, KEEL-040, KEEL-041, KEEL-042
- **US-04.2**: As a *Keel programmer*, I want overflow, bounds and division checked by proof, so that my code has no undefined behaviour and no run-time checks. Delivered by: KEEL-033, KEEL-037
- **US-04.3**: As a *Keel programmer*, I want a counterexample when a proof fails, so that I see the input that breaks my code. Delivered by: KEEL-034
- **US-04.4**: As an *AI agent*, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop. Delivered by: KEEL-004, KEEL-035, KEEL-038, KEEL-039
- **US-04.5**: As a *maintainer*, I want evidence that the prover is sound, so that users can trust a green build. Delivered by: KEEL-044, KEEL-043

### E05: Code Generation, Driver and Runtime

- **US-05.1**: As a *Keel programmer*, I want `keel run` to build and execute my program, so that I get a working binary in one step. Delivered by: KEEL-054
- **US-05.2**: As a *Keel programmer*, I want readable generated C with #line mapping, so that I can debug with gdb/lldb. Delivered by: KEEL-052, KEEL-053, KEEL-056, KEEL-058, KEEL-057, KEEL-059, KEEL-061
- **US-05.3**: As a *CI engineer*, I want stable exit codes and a project file, so that builds are scriptable. Delivered by: KEEL-050, KEEL-051, KEEL-055
- **US-05.4**: As a *Keel programmer*, I want built-in test blocks, so that I have smoke tests next to my code. Delivered by: KEEL-060

### E06: Ownership and Memory

- **US-06.1**: As a *Keel programmer*, I want use-after-move and aliasing errors at compile time, so that memory bugs never reach run time. Delivered by: KEEL-070, KEEL-071, KEEL-075
- **US-06.2**: As a *Keel programmer*, I want no lifetime annotations, so that ownership stays simple. Delivered by: KEEL-072
- **US-06.3**: As a *Keel programmer*, I want heap collections with explicit allocators, so that I control memory in kernels and tools alike. Delivered by: KEEL-073, KEEL-074

### E07: Systems Layer

- **US-07.1**: As an *OS engineer*, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels. Delivered by: KEEL-080, KEEL-081, KEEL-082, KEEL-083, KEEL-088, KEEL-085
- **US-07.2**: As an *auditor*, I want a report of everything trusted, so that I know exactly what to review. Delivered by: KEEL-087
- **US-07.3**: As an *OS engineer*, I want a freestanding target and a bootable example, so that I can start a kernel today. Delivered by: KEEL-084, KEEL-086

### E08: Standard Library

- **US-08.1**: As a *Keel programmer*, I want every std function to carry a contract, so that I never read std source to know what it does. Delivered by: KEEL-090, KEEL-091
- **US-08.2**: As a *Keel programmer*, I want verified collections and algorithms, so that my code inherits their guarantees. Delivered by: KEEL-096, KEEL-092, KEEL-095
- **US-08.3**: As a *Keel programmer*, I want strings, parsing and I/O, so that I can write real CLI tools. Delivered by: KEEL-094, KEEL-093

### E09: Developer Tooling

- **US-09.1**: As a *Keel programmer*, I want one canonical format, so that code reviews are about logic, not style. Delivered by: KEEL-100, KEEL-101
- **US-09.2**: As a *Keel programmer*, I want live proof status in my editor, so that I see what's proven as I type. Delivered by: KEEL-102
- **US-09.3**: As an *AI agent*, I want a guide and stable JSON output, so that I can write Keel and proofs autonomously. Delivered by: KEEL-104, KEEL-105
- **US-09.4**: As a *Keel programmer*, I want `keel explain CODE`, so that every error teaches me something. Delivered by: KEEL-103

### E10: Self-Hosting

- **US-10.1**: As a *maintainer*, I want the compiler written in Keel, so that we dogfood the language every day. Delivered by: KEEL-110, KEEL-111, KEEL-112, KEEL-113, KEEL-114, KEEL-115
- **US-10.2**: As a *packager*, I want a C bootstrap seed, so that Keel builds anywhere with just cc and Z3. Delivered by: KEEL-116
- **US-10.3**: As an *user*, I want laws proven about the compiler, so that the trusted base keeps shrinking. Delivered by: KEEL-117

### E11: Concurrency, Effects and Kernel

- **US-11.1**: As an *OS engineer*, I want interrupt handlers that cannot block or allocate, so that a whole class of kernel bugs is a compile error. Delivered by: KEEL-120, KEEL-123
- **US-11.2**: As an *OS engineer*, I want locks and atomics usable in proofs, so that concurrent kernel code is verified. Delivered by: KEEL-121, KEEL-122
- **US-11.3**: As an *evaluator*, I want a verified microkernel example, so that I can see Keel's promise delivered end to end. Delivered by: KEEL-124

## 10. Waves

A **wave** is a release-sized group of work with a clear exit gate. A **slice** is a thin, end-to-end, demoable increment inside a wave. Every slice crosses several epics and leaves the compiler able to do something new.

| Wave | Name | Indicative length | Goal |
|---|---|---|---|
| W0 | Foundations | 2-3 weeks | The repo builds, CI is green, `keel --version` runs, the test harness and docs site work, and the living docs are in use. |
| W1 | Hello, Proof | 6-8 weeks | The thinnest end-to-end slice: integer functions with `requires`/`ensures` are parsed, typed, **proven with Z3**, compiled to C and run. |
| W2 | Loops and Arrays | 6 weeks | Loops with invariants, arrays and slices with proven bounds, the proof cache, and the must-pass/must-fail corpora. |
| W3 | Data and Laws | 8 weeks | Structs, enums, `match`, invariants, refinement types, spec functions, laws, lemmas, ghost code, modules, and `keel test`. |
| W4 | Ownership and Generics | 10 weeks | Borrow checking with second-class references, moves and drops, `&mut` in proofs, generics, traits with laws, allocators, Box and Vec. |
| W5 | Systems Layer | 8 weeks | Trusted code, FFI, inline asm, layout control, freestanding target, MMIO, `keel audit`, and a kernel that boots in QEMU. |
| W6 | Tooling and Std | 8 weeks | fmt, doc, LSP, SARIF, cvc5 cross-checking, proof stability, strings, HashMap and the agent kit, so the language is pleasant to use every day. |
| W7 | Self-Hosting | 16+ weeks | The compiler is rewritten in Keel, reaches a fixed point, ships a C bootstrap seed, and proves its first laws about itself. |
| W8 | Concurrency and Kernel | open-ended | Effects, atomics, locks, interrupt rules, and a toy microkernel with a verified page allocator and scheduler. |

```mermaid
flowchart LR
    W0["W0 Foundations"]
    W1["W1 Hello, Proof"]
    W2["W2 Loops and Arrays"]
    W3["W3 Data and Laws"]
    W4["W4 Ownership and Generics"]
    W5["W5 Systems Layer"]
    W6["W6 Tooling and Std"]
    W7["W7 Self-Hosting"]
    W8["W8 Concurrency and Kernel"]
    W0 --> W1
    W1 --> W2
    W2 --> W3
    W3 --> W4
    W4 --> W5
    W5 --> W6
    W6 --> W7
    W7 --> W8
```

### Wave exit gates and slices

#### W0: Foundations

The repo builds, CI is green, `keel --version` runs, the test harness and docs site work, and the living docs are in use.

**Exit gate:**

- [ ] `cmake --preset dev && ctest` passes on gcc and clang
- [ ] CI runs build, unit, property, smoke and format lanes
- [ ] Site builds from markdown in CI
- [ ] First DEVLOG entries written

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S0.1 | Buildable skeleton | Repo, CMake presets, CI and a `keel --version` binary | KEEL-001, KEEL-002, KEEL-050 |
| S0.2 | Foundation libraries | support/ and diag/ with laws as properties | KEEL-003, KEEL-004 |
| S0.3 | Test harness | ktest regress/smoke runner, doctest, RapidCheck, fuzz scaffolding | KEEL-005, KEEL-006, KEEL-009 |
| S0.4 | Docs and process | Site pipeline, manual example extraction, living-doc templates and DoD | KEEL-007, KEEL-008 |

#### W1: Hello, Proof

The thinnest end-to-end slice: integer functions with `requires`/`ensures` are parsed, typed, **proven with Z3**, compiled to C and run.

**Exit gate:**

- [ ] `examples/add.kl` proves and runs
- [ ] Removing the `requires` from `add` yields V0003 with a counterexample
- [ ] `examples/hello.kl` prints
- [ ] Manual pages for every W1 feature merged before code

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S1.1 | Parse a function | Lexer, newline rule, parser and Pratt expressions for the W1 subset, behind the pass pipeline | KEEL-010, KEEL-011, KEEL-012, KEEL-013, KEEL-014, KEEL-051 |
| S1.2 | Type a function | Resolver, type checker, HIR and validator for ints, bools, let/var, if and calls | KEEL-015, KEEL-020, KEEL-021, KEEL-023 |
| S1.3 | Prove a contract | logic IR, ISolver/Z3, WP for straight-line code: `add` proves | KEEL-022, KEEL-030, KEEL-031, KEEL-032 |
| S1.4 | Prove safety | Overflow/div/cast obligations and counterexamples | KEEL-033, KEEL-034 |
| S1.5 | Run it | Erase, emit C, cc, rt shim, io.println: hello and add run | KEEL-052, KEEL-053, KEEL-054, KEEL-094 |

#### W2: Loops and Arrays

Loops with invariants, arrays and slices with proven bounds, the proof cache, and the must-pass/must-fail corpora.

**Exit gate:**

- [ ] Binary search, max_of and array sum verified
- [ ] Warm-cache `keel prove` on examples < 200 ms
- [ ] Mutation testing kills ≥ 95% of mutants
- [ ] Fuzzers for lexer and parser run nightly

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S2.1 | Loops and arrays compile | Syntax, types and codegen for while/for/arrays/slices | KEEL-016, KEEL-024, KEEL-056 |
| S2.2 | Loops and arrays prove | Invariants, havoc, decreases, bounds, quantifiers | KEEL-036, KEEL-037 |
| S2.3 | Fast, explainable proofs | Proof engine, cache, --explain, --timings, keel explain | KEEL-035, KEEL-038, KEEL-039, KEEL-103 |
| S2.4 | Trust the prover | must_pass/must_fail corpora, mutation testing, fuzzing, differential C tests | KEEL-019, KEEL-044, KEEL-058 |
| S2.5 | Projects | keel.toml, keel new, discovery | KEEL-055 |

#### W3: Data and Laws

Structs, enums, `match`, invariants, refinement types, spec functions, laws, lemmas, ghost code, modules, and `keel test`.

**Exit gate:**

- [x] Ring buffer with struct invariant and laws verified
- [x] Multi-module packages build
- [x] std.core, std.option and std.result verified
- [x] `keel test` runs test blocks

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S3.1 | Data types | struct/enum/match/refinement syntax and typing | KEEL-017, KEEL-018, KEEL-026 |
| S3.2 | Specs and laws | Datatype encoding, invariants, spec fn, laws, lemmas, ghost, std.spec | KEEL-040, KEEL-041, KEEL-096 |
| S3.3 | Modules and core std | use/pub/multi-file, std.core/option/result | KEEL-025, KEEL-090 |
| S3.4 | Run data programs | C codegen for data types, --paranoid, keel test | KEEL-057, KEEL-059, KEEL-060 |

#### W4: Ownership and Generics

Borrow checking with second-class references, moves and drops, `&mut` in proofs, generics, traits with laws, allocators, Box and Vec.

**Exit gate:**

- [ ] Ownership regress suite (≥ 100 cases) passes
- [ ] Vec<T> verified against a seq<T> model
- [ ] Generic verified sort in std.slice
- [ ] Benchmarks within 10% of C

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S4.1 | Borrow checker | KIR, moves, borrows, &mut in proofs, validator | KEEL-042, KEEL-070, KEEL-071, KEEL-072, KEEL-075 |
| S4.2 | Heap | Drop, Alloc, Box, Vec | KEEL-073, KEEL-074 |
| S4.3 | Generic code | Generics, monomorphization, traits with laws | KEEL-027, KEEL-028, KEEL-126 |
| S4.4 | Verified std algorithms | std.num, std.mem, std.slice | KEEL-091, KEEL-092 |

#### W5: Systems Layer

Trusted code, FFI, inline asm, layout control, freestanding target, MMIO, `keel audit`, and a kernel that boots in QEMU.

**Exit gate:**

- [ ] `examples/kernel/hello` boots in QEMU in CI and prints over serial
- [ ] rt/ verified with CBMC
- [ ] `keel audit` reports < 5% trusted lines in std

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S5.1 | Trusted boundary | trusted fn/blocks, raw pointers, extern C | KEEL-080, KEEL-081 |
| S5.2 | Hardware control | asm, layout attributes, @bitvector, const generics | KEEL-082, KEEL-083, KEEL-088, KEEL-125 |
| S5.3 | Freestanding | Freestanding target, CBMC rt, std.mmio | KEEL-084, KEEL-085 |
| S5.4 | Boot | QEMU kernel example and keel audit | KEEL-086, KEEL-087 |

#### W6: Tooling and Std

fmt, doc, LSP, SARIF, cvc5 cross-checking, proof stability, strings, HashMap and the agent kit, so the language is pleasant to use every day.

**Exit gate:**

- [ ] LSP shows proof status in VS Code and Neovim
- [ ] Nightly stability run with 0 flaky proofs
- [ ] Agent kit validated: an agent completes 3 tickets end to end
- [ ] Benchmarks within 5% of C

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S6.1 | Editor experience | fmt, doc, lsp | KEEL-100, KEEL-101, KEEL-102 |
| S6.2 | Std for real programs | str, HashMap | KEEL-093, KEEL-095 |
| S6.3 | Assurance and agents | stability, cvc5 cross-check, SARIF, agent kit, benchmarks | KEEL-043, KEEL-061, KEEL-104, KEEL-105 |

#### W7: Self-Hosting

The compiler is rewritten in Keel, reaches a fixed point, ships a C bootstrap seed, and proves its first laws about itself.

**Exit gate:**

- [ ] stage2 == stage3 byte for byte
- [ ] Seed builds with only cc + Z3
- [ ] Lexer laws proven in Keel
- [ ] C++ compiler retired

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S7.1 | Self-host the lexer | Gap audit, lexer port | KEEL-110, KEEL-111 |
| S7.2 | Self-host the front end | Parser, resolver, types, ownership | KEEL-112, KEEL-113 |
| S7.3 | Self-host the back end | VC gen, Z3 FFI, C backend, driver, fixed point | KEEL-114, KEEL-115 |
| S7.4 | Retire C++ | Seed, retirement, first compiler laws proven | KEEL-116, KEEL-117 |

#### W8: Concurrency and Kernel

Effects, atomics, locks, interrupt rules, and a toy microkernel with a verified page allocator and scheduler.

**Exit gate:**

- [ ] IRQ handler calling a blocking fn is rejected
- [ ] Page allocator never double-allocates (proven)
- [ ] Round-robin scheduler fairness law proven

| Slice | Name | Delivers | Tickets |
|---|---|---|---|
| S8.1 | Effects | Effect annotations and checking | KEEL-120 |
| S8.2 | Shared state | Atomics and SpinLock with ghost tokens | KEEL-121, KEEL-122 |
| S8.3 | Interrupts | IRQ rules | KEEL-123 |
| S8.4 | Microkernel | Verified allocator and scheduler | KEEL-124 |

## 11. Dependencies

| Dependency | Version policy | Used for | Risk |
|---|---|---|---|
| Z3 | Pinned minor version | Proofs | R-01, R-02 in RISKS |
| cvc5 | Pinned (W6+) | Cross-checking | low |
| C compiler (gcc/clang) | gcc ≥ 11, clang ≥ 14 | Build the compiler and generated C | R-05 |
| CMake | ≥ 3.25 | Build | low |
| doctest, RapidCheck | Vendored / FetchContent | Tests | low |
| CBMC | Latest stable (W5+) | Verifying `rt/` | low |
| QEMU | Latest stable (W5+) | Kernel CI | low |
| Python 3 + `markdown` | Docs site only | `tools/site/build.py` | low |

## 12. Risks

Maintained in [`living/RISKS.md`](../living/RISKS.md). The top three at baseline are: SMT instability (R-01), unsoundness in the VC generator (R-02), and scope creep delaying self-hosting (R-07).

## 13. Success metrics

See [Problem Statement §7](00-problem-statement.md#7-how-we-will-know-it-worked). They are reviewed at every wave exit and recorded in the DEVLOG.

## 14. Open questions

Tracked in [`living/OPEN_QUESTIONS.md`](../living/OPEN_QUESTIONS.md). Each one is resolved by an ADR.
