---
title: ADR-0011: Arithmetic in specs is mathematical
section: adr
summary: Integer semantics in contracts.
---

# ADR-0011: Arithmetic in specs is mathematical

**Status:** Accepted · **Date:** 2026-11-17

## Context
In contracts, users mean mathematical statements. `requires a + b <= u32.MAX` would be meaningless if `a + b` wrapped.

## Decision
Inside `requires`, `ensures`, `invariant`, `decreases`, `spec fn`, `law` and ghost code, integer operations are **mathematical** (unbounded). In exec code they are **machine** operations, and overflow is a proof obligation.

## Consequences
- Good: contracts read like maths and stay short (P3).
- Cost: users must learn that the same `+` means different things in the two contexts. Mitigated by the rule being purely syntactic (where the expression appears) and by `keel-arith(7)`.
