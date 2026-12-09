---
title: ADR-0004: Ownership with second-class references
section: adr
summary: The memory model that makes verification cheap.
---

# ADR-0004: Ownership with second-class references

**Status:** Accepted · **Date:** 2026-11-17

## Context
The hardest part of verifying C is aliasing. Rust-style lifetimes solve aliasing but add a whole annotation language.

## Decision
We will use **ownership with second-class references**: `&T` and `&mut T` (and any type containing them, such as `str` or `Option<&T>`) may be parameters, locals and returns (a returned reference borrows from the first reference parameter), but are never stored in data structures. No lifetime annotations exist.

## Consequences
- Good: the verifier models `&mut T` as value-in/value-out. There is no heap reasoning, no separation logic and no frame clauses. `&mut` is the frame.
- Good: a much smaller language than Rust. Borrow checking is intraprocedural.
- Cost: no borrowed iterators or self-referential structures. Use indices, owned handles, or callbacks. We accept this for systems code.
- Cost: some APIs need restructuring compared to Rust idioms. The manual has a "patterns" section.

## Alternatives considered
| Option | Why not |
|---|---|
| Rust lifetimes | Large annotation burden. Harder to explain to agents. |
| Raw pointers + separation logic | The cost Keel exists to avoid. |
| GC | Unsuitable for kernels. |
