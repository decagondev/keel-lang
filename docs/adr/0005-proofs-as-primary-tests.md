---
title: ADR-0005: Proofs as the primary test; smoke and regression tests forever
section: adr
summary: How testing evolves as proofs become available.
---

# ADR-0005: Proofs as the primary test; smoke and regression tests forever

**Status:** Accepted · **Date:** 2026-11-17

## Context
The owner wants regression and smoke tests from day one, but rules and proofs as the main testing construct as soon as possible.

## Decision
We will write every behavioural rule as a **law** from wave 0. It is enforced by the strongest tool available in each wave: RapidCheck property, then CBMC (for `rt/`), then Keel proof. Example-based unit tests are pruned once a law proves the same behaviour. **Smoke and regression tests are never deleted.**

## Consequences
- Good: the test suite converges on a small set of laws plus guardrails.
- Good: every fixed bug leaves a regression test, and ideally a law that would have caught it (recorded in BUGS_AND_MITIGATIONS).
- Cost: discipline to keep `living/ASSURANCE_LEDGER.md` current.
