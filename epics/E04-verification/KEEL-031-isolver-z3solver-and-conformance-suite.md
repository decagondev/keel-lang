---
title: "KEEL-031: ISolver, Z3Solver and conformance suite"
section: tickets
summary: "Solver interface and Z3 backend; conformance formulas with known verdicts that every solver must pass."
---

# KEEL-031: ISolver, Z3Solver and conformance suite

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.3 Prove a contract |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-030](KEEL-030-logic-solver-agnostic-formula-ir.md) |
| Status | Done |

## Summary

Solver interface and Z3 backend; conformance formulas with known verdicts that every solver must pass.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] ISolver interface + SolverResult
- [x] Z3Solver via z3++.h, translating logic IR
- [x] Timeouts and resource limits
- [x] Model extraction
- [x] Conformance suite (≥ 50 formulas)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Conformance suite passes
- Unknown is reported with reason
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: Liskov conformance for ISolver

## Outcome

- **ISolver interface + SolverResult:** `keel/smt.h`. `check(query, limits)` returns Valid, Invalid with a model, or Unknown with a reason; an ill-formed query is Unknown, never a crash.
- **Z3Solver, translating logic IR:** `make_z3_solver()`. It uses Z3's **C API**, not `z3++.h`: with exceptions off (ADR-0010) `z3++.h` ignores errors. Each check gets a fresh context, binders become fresh constants, and shared terms are translated once. See docs/architecture/08-proof-engine.md section 10.
- **Timeouts and resource limits:** `Limits` has a timeout (default 2 s), a deterministic resource limit and a seed.
- **Model extraction:** a value for every free variable, Int (128-bit) and Bool.
- **Conformance suite:** 56 queries in `tests/harness/smt_conformance.h`.
- **Acceptance:** the suite passes on Z3, and Unknown comes with a reason (tested on a Fermat cubic with a 50 ms budget).
- **Laws:**
  - SMT-001: Z3 agrees with the evaluator
  - SMT-002: the conformance suite, the Liskov law
  - SMT-003: the printed SMT-LIB and the direct translation agree

  SMT-001 and SMT-003 pass at 100k.
- **Mutations:** 14; 13 caught, and S4 is equivalent.
