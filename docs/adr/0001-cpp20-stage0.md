---
title: ADR-0001: C++20 for the stage-0 compiler
section: adr
summary: Why the first compiler is C++20 and not C, Rust or OCaml.
---

# ADR-0001: C++20 for the stage-0 compiler

**Status:** Accepted · **Date:** 2026-11-17

## Context
The first compiler must be fast to write, fast to run, link Z3 natively, and later hand off to a self-hosted compiler. The project owner wants C or C++.

## Decision
We will write stage 0 in **C++20**, with no exceptions, no RTTI, arenas for IR, and an in-house `Result<T,E>`.

## Consequences
- Good: Z3's C++ API, `std::variant`, `std::span`, containers. No months spent building data structures as in C.
- Good: compiles everywhere with GCC ≥ 11 and Clang ≥ 14.
- Cost: C++ memory-safety risk inside the compiler. Mitigated by arenas (no manual frees), ASan/UBSan in CI, fuzzing, and the fact that the compiler's own bugs mostly cause *rejections*, not unsoundness. Only the TCB stages are safety-critical.
- Follow-up: retire C++ after self-hosting (ADR to come in wave 7).

## Alternatives considered
| Option | Why not |
|---|---|
| C11 | Too much infrastructure to hand-build (maps, vectors, variants). |
| C++23 | `std::expected` is nice, but toolchain support is still uneven in 2026 for embedded and CI images. Revisit later. |
| Rust / OCaml | Good choices technically, but outside the owner's stated preference. Self-hosting removes the host language later anyway. |
