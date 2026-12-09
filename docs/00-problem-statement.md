---
title: Problem Statement
section: design
summary: What Keel exists to solve, for whom, and how we will know it worked.
---

# Problem Statement

> **Keel** is a systems programming language in which the rules a program must obey are written next to the code and *proven* by the compiler before a binary is produced. Proofs cost nothing at run time. If it compiles, the laws hold.

## 1. The problem

Systems software (kernels, drivers, file systems, network stacks, embedded firmware, command-line tools) is still mostly written in C and C++. That code has three problems that compound each other.

### 1.1 Memory-unsafe by default
Microsoft and the Chromium project have both reported that roughly **70% of their serious security bugs are memory-safety bugs**: out-of-bounds access, use-after-free, overflow-driven corruption. C and C++ make these bugs easy to write and hard to see.

### 1.2 Safe is not the same as correct
Rust removed most memory-safety bugs from safe code, which was a major step forward. But a memory-safe scheduler can still starve a task, a memory-safe parser can still accept a malformed packet, and a memory-safe allocator can still hand out the same block twice through a logic error. **Tests only sample behaviour.** They check the inputs someone thought of, and bugs live in the inputs nobody thought of.

### 1.3 Verification exists but is bolted on
Tools that *prove* behaviour exist: Frama-C, CBMC, SPARK, Dafny, F\*, Verus, Lean, seL4's Isabelle proofs. Each falls short for everyday systems work in at least one way:

| Tool family | Gap for systems work |
|---|---|
| C verifiers (Frama-C, CBMC) | Retrofitted onto a language full of undefined behaviour and aliasing. Most proof effort goes into proving pointers do not overlap. |
| Proof languages (Lean, Rocq, Agda) | Not systems languages. Slow or extracted code, steep learning curve. |
| Verified languages (Dafny, F\*) | Garbage-collected or high-level targets. Weak story for bare metal. |
| Verus / SPARK | Closest to the goal. Bound to a host language's syntax, complexity and build model. |

### 1.4 Code volume now outpaces review
AI agents now write a large and growing share of code. Human review does not scale to that volume. **Machine-checked laws do.** A proof checker does not get tired at line 4,000 of a diff.

## 2. The opportunity

Three facts, taken together, make a new language worthwhile:

1. **Ownership makes proofs cheap.** If the type system guarantees no shared mutable aliasing, a `&mut T` parameter is just "a value in, a value out". The prover never reasons about a heap of pointers. Verus showed this works.
2. **SMT solvers are fast and free.** Z3 and cvc5 discharge most systems-level obligations (bounds, overflow, simple invariants) in milliseconds.
3. **AI can write the tedious parts of proofs.** Loop invariants and helper lemmas were the main cost of verification. An agent working in a fast check loop can produce them, and the checker rejects any that are wrong.

## 3. What Keel is

A small, terse, statically typed systems language that:

- **Compiles to C11 first** (and later LLVM), so it runs anywhere a C compiler does, including bare metal.
- **Has no garbage collector and no runtime** beyond a tiny freestanding C shim.
- **Uses ownership and second-class references** so safe code cannot alias mutable memory.
- **Has contracts and laws in the language**: `requires`, `ensures`, `invariant`, `decreases`, `law`, `spec fn`. They are proven at compile time by an SMT solver and erased afterwards.
- **Proves the absence of undefined behaviour by default**: every integer overflow, out-of-bounds index, division by zero and lossy cast is a proof obligation, not a run-time check.
- **Keeps unproven code small and visible**: inline assembly, device registers and raw pointers live only in `trusted` code with assumed contracts. Reviewers audit those few lines, and the compiler proves the rest.
- **Reads easily for humans, LLMs and scripts**: one obvious way to write things, no macros, keywords spelled as plain English words, and machine-readable diagnostics.

```keel
fn add(a: u32, b: u32) -> u32
    requires a + b <= u32.MAX
    ensures result == a + b
= a + b
```

Four lines. The compiler proves the addition cannot overflow, proves the result is correct, and then emits plain C with no checks in it.

## 4. Who it is for

| Persona | Needs | Keel gives |
|---|---|---|
| **Sam, systems developer** | Write CLI tools and daemons faster than in C without fearing CVEs | Memory safety plus proven bounds and overflow freedom, with C-level speed |
| **Oksana, OS / firmware engineer** | Drivers and kernels where a bug means a bricked device | `trusted` hardware layer, freestanding target, laws like "this scheduler never starves" |
| **Ada, the AI agent** | A tight loop for producing code it can show is correct | Sub-second checks, JSON diagnostics with counterexamples, laws stated by humans and proofs written by agents |
| **Rui, reviewer / auditor** | Know what to read | Audit the laws and the `trusted` blocks. Everything else is machine-checked. |
| **Lin, language contributor** | A codebase that is easy to work on | Modular C++20 compiler, manual-first process, living docs |

## 5. Goals

1. **G1 – If it compiles, the stated laws hold**, for every input, with no run-time cost.
2. **G2 – No undefined behaviour in non-`trusted` code**, by proof rather than by run-time checks.
3. **G3 – Fast feedback**: median proof check under 1 s per 1,000 lines of code on a laptop, with results cached incrementally.
4. **G4 – C-class performance**: generated code within 5% of equivalent hand-written C on the benchmark suite.
5. **G5 – Small and learnable**: the whole language fits in a ~60-page manual, and a C or Rust developer is productive in a day.
6. **G6 – Can build an operating system**: freestanding target, inline assembly, device registers, a booting toy kernel by wave 8.
7. **G7 – Self-hosting**: the Keel compiler is eventually written in Keel and proves laws about itself.

## 6. Non-goals (deliberately)

- **Not a general theorem prover.** No tactic language and no full dependent types. If the SMT solver cannot prove something with modest hints, the code should be restructured or the claim marked `trusted`.
- **No garbage collector**, no exceptions, no inheritance, no macros, no operator overloading beyond arithmetic traits.
- **No implicit run-time checks** standing in for proofs. A `--paranoid` build mode may add them as defence in depth, but safety never depends on them.
- **Concurrency proofs are out of scope until wave 8.** Earlier waves are single-threaded or `trusted` at thread boundaries.
- **Not a C++ replacement for every domain.** The focus is kernels, drivers, embedded systems, protocol code and systems tools.

## 7. How we will know it worked

| Metric | Target | Measured by |
|---|---|---|
| Proven example corpus | Binary search, ring buffer, bitmap allocator, packet parser, UART driver all verified | `tests/proofs/` in CI |
| Proof time | p50 < 1 s / KLOC, p95 < 5 s / KLOC | `keel prove --timings` in CI |
| Proof stability | 0 flaky obligations across 5 solver seeds | `keel prove --stability 5` nightly |
| Runtime performance | ≤ 5% slower than C | `bench/` suite |
| Trusted code ratio | < 5% of lines in the std library and kernel | `keel audit` report |
| Learnability | New contributor ships a ticket in week one | Onboarding survey |
| Escaped bugs in proven code | 0 caused by Keel unsoundness | `living/BUGS_AND_MITIGATIONS.md` |

## 8. Why the name

A keel is the spine under a ship that keeps it upright when the wind pushes sideways. The proofs play that role for the program. The name is a placeholder until the project picks a final one. To rename, search and replace `Keel`/`keel` and the `.kl` extension.
