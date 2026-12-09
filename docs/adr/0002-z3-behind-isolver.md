---
title: ADR-0002: Z3 first, behind an ISolver interface
section: adr
summary: Solver choice and abstraction.
---

# ADR-0002: Z3 first, behind an ISolver interface

**Status:** Accepted · **Date:** 2026-11-17

## Context
Proofs need an SMT solver from wave 1. Solver bugs and version drift are TCB risks.

## Decision
We will use **Z3 (pinned version) through its C++ API** behind an `ISolver` interface that speaks Keel's solver-agnostic `logic` IR. cvc5 is added in wave 6 for cross-checking.

## Consequences
- Good: the most widely used solver, strong integer arithmetic, MIT licence.
- Good: `SmtLibFileSolver` allows replaying any query outside Keel.
- Cost: an extra IR layer (`logic`). This is accepted because it also keeps `vc` testable without a solver.
