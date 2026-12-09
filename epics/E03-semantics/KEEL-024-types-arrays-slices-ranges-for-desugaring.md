---
title: "KEEL-024: Types: arrays, slices, ranges, for-desugaring"
section: tickets
summary: "Array/slice types, indexing, `.len`, ranges, `for` desugared to `while` with auto invariant and decreases."
---

# KEEL-024: Types: arrays, slices, ranges, for-desugaring

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.1 Loops and arrays compile |
| Story | US-03.1: as a Keel programmer, I want type errors that say what was expected and what was found, so that I understand mistakes immediately |
| Depends on | [KEEL-016](../E02-front-end/KEEL-016-syntax-loops-arrays-ranges-quantifiers.md), [KEEL-023](KEEL-023-hir-and-hir-validator.md) |
| Status | Done |

## Summary

Array/slice types, indexing, `.len`, ranges, `for` desugared to `while` with auto invariant and decreases.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-types(7)](../../manual/keel-types.7.md)
- [keel-control(7)](../../manual/keel-control.7.md)

## Subtasks

- [x] Array/slice types and coercion `&[T;N]` → `&[T]`
- [x] Index typing (usize)
- [x] for desugaring with generated invariant
- [x] Quantifier binder typing
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- W2 examples type-check
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Types:** `[T; n]` (length from a literal or a `const`), `[T]`, `&T`, `&mut T` and `Range<T>`. The coercions are `&[T; n]` to `&[T]` and `&mut T` to `&T`, and nothing else converts.
- **Typing:** indexing takes a `usize` (or a range, giving a slice) through references; `.len` is a `usize`; a `str` indexes as `u8`; array literals and `[v; n]`; `*`, `&` and `&mut`.
- **`for`:** it needs a range, else T0001. Its variable, like a quantifier binder's, has the range's element type.
- **Desugaring:** a `for` becomes a block that binds the bounds once and declares a `var`, then a `while` with:
  - the generated invariant `start <= i && (start <= end ==> i <= end)`
  - the user's invariants
  - `decreases end - i`, unless the user gave a measure
  - a step that `continue` cannot skip

  `a..=b` breaks at its last value instead of overflowing. See docs/architecture/05-type-checker.md section 6.
- **HIR:** Index, Array, Repeat and Len nodes, and assignment to elements and through `&mut`. The validator has a rule for each, with a bad-tree test for each.
- **Acceptance:** the W2 examples binary_search and max_of type-check and lower with no T error, and validate. Array sum is in the `regress/hir/sequences.ktest` golden.
- **Bugs:** BUG-0025 (`usize`/`isize` suffixes ignored by the checker) and BUG-0026 (fmt printed `& &u8` as `&&u8`) are fixed, and `[true, 1, 2]` gives one message.
- **Laws:** no new law. The typed and AST generators now make the new forms. TC-001, TC-002, MODE-001, TY-001, HIR-001 and PARSE-001 pass at 100k.
- **Mutations:** 32, all caught.
- **Open:** Q-11 (take literal suffixes from the lexer's token) and Q-12 (infer an unannotated literal array's type from its later use).
