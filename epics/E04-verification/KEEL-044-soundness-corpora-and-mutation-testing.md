---
title: "KEEL-044: Soundness corpora and mutation testing"
section: tickets
summary: "tests/proofs/must_pass, must_fail, and a mutation tool over verified examples."
---

# KEEL-044: Soundness corpora and mutation testing

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.4 Trust the prover |
| Story | US-04.5: as a maintainer, I want evidence that the prover is sound, so that users can trust a green build |
| Depends on | [KEEL-037](KEEL-037-arrays-slices-bounds-and-quantifiers.md) |
| Status | Done |

## Summary

tests/proofs/must_pass, must_fail, and a mutation tool over verified examples.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] must_pass corpus (≥ 30 programs)
- [x] must_fail corpus (≥ 1 per V-code)
- [x] Mutation tool: flip comparisons, drop invariants, off-by-one constants
- [x] CI lane `proofs`
- [x] Mutation score report
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- ≥ 95% of mutants killed
- Every V-code has a must_fail test
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Meta: survivors are triaged in BUGS_AND_MITIGATIONS

## Outcome

- **Corpora:** 33 must_pass programs; must_fail covers every V-code (V0001 to V0015; V0012 and V0013 XFAIL on KEEL-040 and KEEL-041) plus three soundness traps. Architecture: [08 §14](../../docs/architecture/08-proof-engine.md).
- **Mutation tool:** `tools/mutate/keel_mutate.py`, with comparison, constant and drop-invariant mutations; claim lines and signatures are never mutated, and only functions with an `ensures` are scored. Tested by five `proofs/mutation/tool-*` ktests.
- **CI lane `proofs`:** `tools/ci/lane.sh proofs`, a job on every PR behind `ci-ok` (about a minute), uploading the score report `build/mutation.json`. [Testing Strategy §6.4](../../docs/04-testing-strategy.md).
- **Score: 97.8%** (351 of 359 scored mutants killed; 35 equivalent survivors not scored, 8 weak). VC-002 is Tested.
- **Survivors** are triaged in `tests/proofs/mutation/triage.txt`, which BUGS_AND_MITIGATIONS "Mutation survivor triage" points to: the lane keeps it exact. None showed a VC generator bug.
- **Found:** Q-15, a recursive spec fn cannot be a loop invariant under fuel-1 expansion (for KEEL-041).
