---
title: ADR-0006: Integers encoded as SMT Int; bit-vectors opt-in
section: adr
summary: Encoding choice for machine integers.
---

# ADR-0006: Integers encoded as SMT Int; bit-vectors opt-in

**Status:** Accepted · **Date:** 2026-11-17

## Context
Machine integers can be encoded as bit-vectors (exact, slow for arithmetic facts) or mathematical integers with range facts (fast, inexact for bitwise operations).

## Decision
We will encode integers as **`Int` with range facts**. Bitwise operators are uninterpreted with axioms by default. Functions marked `@bitvector` are encoded with exact bit-vectors.

## Consequences
- Good: bounds and overflow obligations, the vast majority, solve in milliseconds.
- Cost: bit-twiddling code needs `@bitvector` and may be slower to prove. This is visible and local.
