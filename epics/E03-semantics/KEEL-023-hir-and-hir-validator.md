---
title: "KEEL-023: HIR and HIR validator"
section: tickets
summary: "Lower typed AST to HIR (desugaring), plus an independent validator run in debug builds and tests."
---

# KEEL-023: HIR and HIR validator

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.2 Type a function |
| Story | US-03.1: as a Keel programmer, I want type errors that say what was expected and what was found, so that I understand mistakes immediately |
| Depends on | [KEEL-021](KEEL-021-type-checker-core.md) |
| Status | Done |

## Summary

Lower typed AST to HIR (desugaring), plus an independent validator run in debug builds and tests.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] HIR node set
- [x] Lowering from AST
- [x] Validator: types present, modes consistent, no Error nodes
- [x] Dump: `keel check --dump-hir`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Validator runs on every regress test in debug CI
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: validator accepts every HIR produced from accepted programs

## Outcome

- **HIR node set:**
  - `keel/hir.h`: expressions, statements, functions, consts and locals, each expression with a type and a mode
  - the TypeTable moved here, and `DefId` to support
- **Lowering from AST:** `types::lower`, with the compound assignment, chain and `T.MIN`/`T.MAX` desugarings. Later-wave constructs are Opaque.
- **Validator:** types present and not errors, operand/branch/argument/return agreement, literals fitting, assignments to `var` only, modes consistent, no Error nodes. Unit-tested on hand-built bad trees.
- **Dump:** `checkdump --hir`, the stand-in for `keel check --dump-hir` until the driver (KEEL-050), with goldens.
- **Acceptance:** the validator runs on every accepted regress input, example and seed, in every build (`hir_validates_every_accepted_input`), and in every `checkdump` run.
- **Laws:**
  - HIR-001 ("validator accepts every HIR produced from accepted programs", W1 with no Opaque node) passes at 100k.
  - 9 mutations, all caught.

