---
title: "KEEL-043: Proof stability and cvc5 cross-check"
section: tickets
summary: "Seeded re-runs to find flaky proofs, cvc5 backend, disagreement reporting."
---

# KEEL-043: Proof stability and cvc5 cross-check

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.3 Assurance and agents |
| Story | US-04.5: as a maintainer, I want evidence that the prover is sound, so that users can trust a green build |
| Depends on | [KEEL-038](KEEL-038-proof-cache.md) |
| Status | Done |

## Summary

Seeded re-runs to find flaky proofs, cvc5 backend, disagreement reporting.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-prove(1)](../../manual/keel-prove.1.md)

## Subtasks

- [x] --stability N with random seeds
- [x] W0100 flaky proof warning
- [x] Cvc5Solver passing conformance
- [x] --cross cvc5 with disagreement = ICE-level bug
- [x] Nightly CI lanes
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Nightly: zero flaky obligations in std + examples
- Zero solver disagreements
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: ISolver conformance for cvc5

## Outcome

Done on 2026-11-25.

- **cvc5 1.3.1** is a second `ISolver`, through its C API in process (compiler/smt/src/cvc5.cpp). It is optional at build time: cmake/KeelCvc5.cmake finds it through `CVC5_ROOT`, with `KEEL_CVC5=AUTO|ON|OFF`. CI downloads the pinned static release, checked against its SHA-256 (`lane.sh deps`).
- **Laws:**
  - conformance on cvc5 (SMT-002);
  - Z3 and cvc5 never disagree (SMT-006, a property law over generated queries and bit-vector terms).
- **`--stability n`** proves under seeds 0 to n without the cache. A changed verdict is W0100, whose note lists the seeds (STAB-001).
- **`--cross z3|cvc5`** sends every obligation to both solvers and prints a summary line. A disagreement is an internal compiler error (exit 3), with both verdicts and the SMT-LIB. keel.toml's `proof.solver = "cvc5"` works in `keel prove` and `keel lsp` (CROSS-001).
- **The nightly lane `cross`** (tools/ci/cross_check.py) covers std, the examples and the proof corpus under 6 seeds and cvc5.
- **Acceptance:**
  - 117 inputs, 4,593 obligations;
  - **0 flaky, 0 disagreements**;
  - 71 obligations cvc5 could not decide in time, and 1 Z3 could not, both counted;
  - examples/parse_u32.kl is expected to fail until KEEL-093 adds string proofs.
- **Mutation:** 42 mutants, 39 caught. The other three are triaged as equivalent or unobservable: cvc5's seed, an empty `or` that is never built, and triggers, which affect only speed.

