---
title: "KEEL-075: Independent ownership validator"
section: tickets
summary: "A second, simpler checker for the no-aliasing invariant used in debug builds and tests."
---

# KEEL-075: Independent ownership validator

| Field | Value |
|---|---|
| Epic | [E06 Ownership and Memory](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.1 Borrow checker |
| Story | US-06.1: as a Keel programmer, I want use-after-move and aliasing errors at compile time, so that memory bugs never reach run time |
| Depends on | [KEEL-072](KEEL-072-borrow-checking-with-second-class-references.md) |
| Status | Done |

## Summary

A second, simpler checker for the no-aliasing invariant used in debug builds and tests.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Validator over KIR
- [x] Run on every test in debug CI
- [x] Disagreement = ICE
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Zero disagreements on the corpus
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: checker accepts ⇒ validator accepts

## Outcome

Done.

- **The validator:** `own::check_aliasing` (architecture 06 section 10). It runs on every accepted program in assertion builds; a disagreement is an internal compiler error.
- **Acceptance:** zero disagreements, both on the corpus (every test in the dev and sanitizer presets) and on ALIAS-001's generated programs (10,000 per run, 60,000 checked once).
- **Law:** ALIAS-001 (checker accepts ⇒ validator accepts) is at Property. BORROW-001's evidence now includes it, so generated programs test the checker against an independent implementation.
- **Found:** BUG-0037, a soundness hole in the borrow checker (passing a `&mut` under a shared reborrow through it), fixed.
