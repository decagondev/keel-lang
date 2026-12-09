---
title: "KEEL-037: Arrays, slices, bounds and quantifiers"
section: tickets
summary: "Seq encoding, index bounds obligations, forall/exists with automatic triggers."
---

# KEEL-037: Arrays, slices, bounds and quantifiers

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.2 Loops and arrays prove |
| Story | US-04.2: as a Keel programmer, I want overflow, bounds and division checked by proof, so that my code has no undefined behaviour and no run-time checks |
| Depends on | [KEEL-036](KEEL-036-loops-invariants-havoc-termination.md) |
| Status | Done |

## Summary

Seq encoding, index bounds obligations, forall/exists with automatic triggers.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-contracts(7)](../../manual/keel-contracts.7.md)
- [keel-proving(7)](../../manual/keel-proving.7.md)

## Subtasks

- [x] Seq/array encoding with length
- [x] Bounds obligations V0004
- [x] Quantifier encoding with range guards
- [x] Trigger selection + `@trigger(...)` override
- [x] Array update encoding
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- binary_search proves
- Off-by-one mutant fails with V0004
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:**
  - keel-contracts(7) VERIFICATION: indexing and slicing bounds, arrays as values, `&mut` arguments, quantifiers and triggers
  - keel-proving(7): a QUANTIFIERS section (triggers, witnesses, `@trigger`, guarding, pairwise order facts), and READING A FAILURE now shows real output, pinned by `tests/proofs/array-counterexample.ktest`
  - keel-errors(7) V0004: slicings, and a fix
- **Seq/array encoding with length:** an Int handle with `%len` and `%at` (`%atb` for bool elements) instead of an SMT sequence sort, so the logic IR keeps its two sorts. Each handle's type brings its facts: the length (`n`, or a usize) and the element ranges. docs/architecture/07-verification.md section 13 has the details.
- **Bounds obligations V0004:** every compiled `a[i]` (`0 <= i < len`) and slicing (`lo <= hi <= len`, `..=` inclusive), through references. Spec indexing makes none.
- **Quantifier encoding with range guards:** `forall`/`exists` over `lo..hi`, `lo..=hi` and typed binders (their type's range). The body is translated in pure mode (no fresh variables), and `old` keeps the bound variables. The HIR gets a real `Quant` node (lowered, validated, dumped, erased, refused by codegen).
- **Trigger selection + `@trigger(...)` override:** `@trigger` as written, else the smallest application covering every bound variable, else a covering multi-pattern (triggers are one multi-pattern). Pinned by vc unit tests.
- **Array update encoding:** `a[i] = v` and nested `a[i][j] = v` make new handles, with the length kept, the element set and every other element kept. The place is evaluated once.
- **Beyond the subtasks:**
  - **`&mut` arguments**, needed once references are read through: after the call the local is the callee's `ensures`'d value, with `old` the value before. Tested by `must_fail/mut-argument.kl`.
  - **Counterexamples** show arrays (`a = [0, 0, 1]`), via probe constants.
- **Acceptance:**
  - **binary_search proves:** the binary search in `tests/proofs/must_pass/arrays.kl` proves, as does `examples/max_of.kl`, which now also runs (`tests/run/max_of.ktest`). examples/binary_search.kl itself returns `Option` (W3, KEEL-040/057). Its `sorted` is now pairwise so that it will prove then: the adjacent form needs induction.
  - **Off-by-one mutant fails with V0004:** `search_off_by_one` in `tests/proofs/must_fail/V0004-bounds.kl`, and the `0..=a.len` loop there.
- **Laws:** SEQ-001 and QUANT-001 at Tested. VC-001 and CEX-001 extended.
- **Mutations:** 27. All are caught except B12, which is equivalent until W4.
