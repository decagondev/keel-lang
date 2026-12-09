---
title: "KEEL-036: Loops: invariants, havoc, termination"
section: tickets
summary: "Loop rule with invariant entry/preservation, havoc of modified variables, decreases checks, break/continue."
---

# KEEL-036: Loops: invariants, havoc, termination

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.2 Loops and arrays prove |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-024](../E03-semantics/KEEL-024-types-arrays-slices-ranges-for-desugaring.md), [KEEL-033](KEEL-033-safety-obligations-overflow-division-casts-shift.md) |
| Status | Done |

## Summary

Loop rule with invariant entry/preservation, havoc of modified variables, decreases checks, break/continue.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-control(7)](../../manual/keel-control.7.md)
- [keel-contracts(7)](../../manual/keel-contracts.7.md)

## Subtasks

- [x] Modified-variable analysis
- [x] Loop rule
- [x] decreases for loops and recursion
- [x] for-loop automatic invariant
- [x] V0005/V0006/V0007 must_fail tests
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- max_of and sum examples prove
- Missing invariant gives V0006 with counterexample
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:**
  - keel-contracts(7) VERIFICATION gets the loop rule and Termination
  - keel-control(7) WHILE gets what is proven and with which code, and the `-> never` exemption
  - keel-proving(7) gets guidance on nonlinear arithmetic
  - keel-errors(7) V0007's fix
  - Q-14 records that no ticket owns `loop { }` (it does not parse) or `@may_diverge` (W5)
- **Modified-variable analysis:** syntactic, over the body and the step, nested branches and loops included. An assigned local, or the root local of an indexed or dereferenced place, is havocked as a fresh version with only its type's range. `&mut` parameters are KEEL-042 (W4).
- **Loop rule:**
  - invariants proven on entry (V0005), assumed at the head
  - the condition evaluated once there
  - the body proven with the condition
  - at its end and at each `continue`: the step, then the invariants again (V0006) and the measure (V0007)
  - exits (condition false, each `break`) joined soundly
  - docs/architecture/07-verification.md section 12
- **decreases for loops and recursion:**
  - a loop's measure is `>= 0` at the head and smaller at the end of the iteration
  - each call within a cycle of calls (computed from the call graph: direct and mutual) is lexicographically below the caller's measure at entry
  - a missing measure is V0007 with no counterexample
  - spec fns are checked too; `-> never` is exempt
- **for-loop automatic invariant:** strengthened to `i == start || (start <= i && i <= end)`, so the prover knows `i == end` after the loop (or `i == start` for an empty range), as keel-control(7) says. The measure is `end - i`.
- **V0005/V0006/V0007 must_fail tests:**
  - one file per code, with V0007 covering 9 cases: a growing measure, a `continue` that skips progress, no measure, recursion that does not shrink, recursion with no measure, mutual recursion, a signed measure going negative in a loop and in recursion, and a non-terminating spec fn
  - `loops-soundness.kl`: four things the prover must not believe
- **Acceptance:**
  - `examples/sum.kl` proves (9 obligations) and runs: `tests/run/sum.ktest`.
  - A missing invariant gives V0006 with a counterexample: `tests/proofs/loop-counterexample.ktest`, each state checked by hand.
  - **max_of** needs quantifiers and indexing, which KEEL-037 proves. Its acceptance moves there.
- **Laws:** VC-003 and TERM-001 added at Tested. VC-001 and CEX-001 extended.
- **Mutations:** T1 to T24, all caught, T20 by the new vc unit tests.
