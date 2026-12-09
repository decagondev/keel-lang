---
title: "KEEL-032: VC generation: straight-line code, requires/ensures, calls"
section: tickets
summary: "WP over passified HIR for let/var/assign/if/return/calls with modular use of callee contracts."
---

# KEEL-032: VC generation: straight-line code, requires/ensures, calls

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.3 Prove a contract |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-022](../E03-semantics/KEEL-022-modes-exec-vs-spec-mathematical-arithmetic-in-sp.md), [KEEL-023](../E03-semantics/KEEL-023-hir-and-hir-validator.md), [KEEL-031](KEEL-031-isolver-z3solver-and-conformance-suite.md) |
| Status | Done |

## Summary

WP over passified HIR for let/var/assign/if/return/calls with modular use of callee contracts.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-contracts(7)](../../manual/keel-contracts.7.md)
- [keel-proving(7)](../../manual/keel-proving.7.md)

## Subtasks

- [x] Manual first: keel-contracts(7) for requires/ensures
- [x] Passification (SSA versions)
- [x] wp for each statement kind
- [x] Call rule (assert pre, assume post)
- [x] Obligation struct with SourceVars
- [x] `keel prove` command
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `add` proves
- Wrong `ensures` yields V0002
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Corpus: must_pass/must_fail seeds for W1

## Outcome

- **Manual first:** keel-contracts(7) VERIFICATION (how each clause is used, each ensures clause separately, calls by contract, spec fn expansion, lemmas, `old`); keel-proving(7) (what each wave proves, and that nothing is skipped); keel-prove(1) (the W1 scope, and each option's wave).
- **Passification (SSA versions):** every let, assignment, join and call result is a fresh variable defined by an equality (docs/architecture/07-verification.md section 11).
- **wp for each statement kind:** forward symbolic execution, equivalent to wp over the passified program: let, var, assignment, `if`, return, blocks, assert, expression statements. Loops and assignment through an index are V0011 (W2).
- **Call rule:** callee requires proven (V0001, labelled with the clause), its result any value of its type, its ensures assumed. Spec fns are expanded, with recursion opaque inside its own expansion; lemmas are calls.
- **Obligation struct with SourceVars:** `vc::Obligation` with kind, span, related span, detail, query and source variables.
- **`keel prove`:** the prove pass after the error barrier, `--timeout`, `--fail-fast`, and `proved N obligations`.
- **Acceptance:** `add` proves (2 obligations), and a wrong `ensures` gives V0002 (`tests/proofs/must_fail/V0002-postcondition.kl`).
- **Corpus:** `tests/proofs/` (VC-001), 5 must_pass and 10 must_fail files.
- **Mutations:** 30 across vc and proof. 29 caught; V22 is equivalent in W1.
