---
title: "KEEL-030: logic/: solver-agnostic formula IR"
section: tickets
summary: "Sorts, terms, formulas, quantifiers; SMT-LIB printer; canonical normalizer for hashing."
---

# KEEL-030: logic/: solver-agnostic formula IR

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.3 Prove a contract |
| Story | US-04.1: as a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold |
| Depends on | [KEEL-003](../E01-foundations/KEEL-003-support-arena-interner-span-sourcemap-result.md) |
| Status | Done |

## Summary

Sorts, terms, formulas, quantifiers; SMT-LIB printer; canonical normalizer for hashing.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Sort/Term/Formula types (arena)
- [x] Builders with simplification of trivial cases
- [x] SMT-LIB2 printer
- [x] Canonical normalization (names, ordering)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Printer output accepted by `z3 -in` for all unit fixtures
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: normalize is idempotent
- Law: alpha-equivalent formulas normalize equal

## Outcome

- **Sort/Term/Formula types:** `keel/logic.h`. Hash-consed `Node`s owned by a `Logic` table (a formula is a Bool term), with sorts Bool and Int, 128-bit literals, variables, uninterpreted functions and quantifiers with triggers. See docs/architecture/08-proof-engine.md section 9.
- **Builders with simplification of trivial cases:** only the ones listed there; sorts are checked by assertion, and names used two ways by `well_formed`.
- **SMT-LIB2 printer:** self-contained scripts, with symbols quoted when needed. **Acceptance:** Z3 parses the printed form of every conformance query and gives its expected verdict (`smt/Z3 reads the SMT-LIB printer's output...`), and SMT-003 checks the same on generated queries.
- **Canonical normalization:**
  - free variables `v0...` by first occurrence, bound `b0...` by position
  - commutative operands sorted by a key that ignores names
  - and/or flattened and deduplicated before sorting
- **Also:** an evaluator, the oracle for the laws.
- **Laws:** LOGIC-001 (idempotent), LOGIC-002 (alpha-equivalent queries normalize equal) and LOGIC-003 (meaning preserved). All pass at 100k.
- **Mutations:** 15, all caught.
