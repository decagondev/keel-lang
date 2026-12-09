---
title: ADR-0003: Emit C11 as the first backend
section: adr
summary: Why C before LLVM.
---

# ADR-0003: Emit C11 as the first backend

**Status:** Accepted · **Date:** 2026-11-17

## Context
We need native code on every platform, including freestanding targets, as early as wave 1.

## Decision
We will emit **readable, UB-free C11** and invoke the system C compiler. LLVM comes after self-hosting, if ever.

## Consequences
- Good: every platform that has a C compiler, from day one. Free optimization from gcc and clang. Easy debugging with `#line`.
- Good: the C output of the self-hosted compiler becomes the bootstrap seed.
- Cost: C's UB rules must be respected by construction (see `09-codegen.md`). Differential and sanitizer testing are mandatory.
- Cost: less control over debug info and some optimizations. Accepted.
