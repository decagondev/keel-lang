---
title: ADR-0010: No exceptions or RTTI in the compiler core
section: adr
summary: Error handling style in C++.
---

# ADR-0010: No exceptions or RTTI in the compiler core

**Status:** Accepted · **Date:** 2026-11-17

## Decision
Compiler libraries build with `-fno-exceptions -fno-rtti`. Errors are `Result<T,E>` or diagnostics. Node kinds are `enum class` dispatched with `switch` and `-Wswitch-enum`.

## Consequences
- Good: explicit control flow, faster builds, and missing cases are caught at compile time.
- Cost: no `dynamic_cast`. Use the `kind` field with `static_cast`, through a checked `as<T>()` helper that asserts in debug builds.
