---
title: "KEEL-041: spec fn, laws, lemmas, ghost code, opacity"
section: tickets
summary: "Spec functions as UF + axioms, module-opaque bodies with reveal and fuel, laws and lemmas as obligations, ghost variables."
---

# KEEL-041: spec fn, laws, lemmas, ghost code, opacity

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.2 Specs and laws |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-040](KEEL-040-datatype-encoding-and-invariants.md), [KEEL-018](../E02-front-end/KEEL-018-syntax-spec-fn-law-lemma-ghost-reveal-by.md) |
| Status | Done |

## Summary

Spec functions as UF + axioms, module-opaque bodies with reveal and fuel, laws and lemmas as obligations, ghost variables.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-spec(7)](../../manual/keel-spec.7.md)
- [keel-proving(7)](../../manual/keel-proving.7.md)

## Subtasks

- [x] spec fn encoding and termination
- [x] Opacity and `reveal f with fuel n`
- [x] law → obligation, proven law → axiom for importers (with KEEL-025)
- [x] lemma calls as assumptions of their ensures
- [x] ghost let
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ring buffer laws prove
- Unrevealed spec fn body is invisible across modules
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Corpus: must_fail for non-terminating spec fn

## Outcome

- **Spec fns (Q-15 resolved).**
  - Every call is a value of one uninterpreted function. At each call it unfolds to an equation with its body, guarded by its `requires`, and the calls in that body are values again, down to the fuel.
  - Call sites meet, so `count.kl`, `digits.kl` and `nested_loops.kl` prove exact specs, and the KEEL-044 weak mutation survivors are gone.
  - Termination of spec fns was already proven (V0007). `must_fail/V0007-termination.kl` has a non-terminating spec fn.
- **Fuel.** `reveal f with fuel n` sets the depth for the whole function, lemma or law.
- **Laws** are proven for every value of their parameters' types, after the `by` block, as V0013 with a counterexample. `examples/door.kl`'s three laws prove, and `examples/ring.kl` has three laws that prove (acceptance 1). A pure `=`-body function is transparent to specs of its module (keel-functions(7)).
- **Lemmas and ghost `let`** already worked (KEEL-022, KEEL-032). A lemma call may now end a block.
- **New in the encoding:**
  - A quantifier over a struct or an enum splits into the type's shapes (every variant).
  - A value built inside a quantifier is a constructor function.
  - Triggers exclude terms with `if`.
- **Front end:** slices are borrowed implicitly in specs (`sorted(a[0..n])`).
- **Manual examples:** they run again (BUG-0032). Two were wrong and are fixed. Fragments use hidden `test-context` blocks. Every W3 keel-spec(7) example passes except `reverse_twice`, which needs std.spec's `seq` (KEEL-096).
- **Not yet (acceptance 2, and the importers half of subtask 3):** "an unrevealed spec fn body is invisible across modules", and "a proven law is a fact for importers". Both need `keel prove` to see more than one module, which is KEEL-025's module graph, done next. This ticket closes there.
- **Tests:**
  - must_pass: `laws.kl`, plus `count`, `digits` and `nested_loops` made exact.
  - must_fail: `laws.kl` (9 places), `spec-soundness.kl`, and `V0013-law.kl` without its XFAIL.
  - `smoke/manual/context_blocks.ktest`, `smoke/manual/rejects_unterminated_context.ktest`.
- **Mutation:** 26 mutants of the encoding, lowering and checker: 25 caught, 1 equivalent (F9). The proofs lane is at 99.8% (424 of 425).
- **Closed with KEEL-025:**
  - An unrevealed spec fn body is invisible across modules, and `reveal` opens it (`regress/modules/proofs.ktest`).
  - A `pub` law is a fact for importers (`regress/modules/ok.ktest`, `examples/stats`).

