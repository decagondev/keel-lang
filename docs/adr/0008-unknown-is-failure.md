---
title: ADR-0008: Solver unknown is a failure; no unproven builds
section: adr
summary: Soundness policy.
---

# ADR-0008: Solver unknown is a failure; no unproven builds

**Status:** Accepted · **Date:** 2026-11-17

## Decision
`unknown` and timeouts are errors (`V0011`). `keel build` always proves. There is no `--skip-proofs`.

## Consequences
- Good: "it compiled" always means "it is proven".
- Cost: slow proofs block builds. Mitigations: cache, `--timings`, opaque spec functions, and `@timeout` per function. A temporary escape is an explicit `trusted` annotation that `keel audit` shows.
