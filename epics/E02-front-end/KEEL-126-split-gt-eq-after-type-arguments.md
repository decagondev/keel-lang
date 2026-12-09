---
title: "KEEL-126: Split `>=` and `>>=` after type arguments"
section: tickets
summary: "`fn f() -> Option<u32>= ...` parses: a `>=` that closes type arguments is `>` then `=`."
---

# KEEL-126: Split `>=` and `>>=` after type arguments

| Field | Value |
|---|---|
| Epic | [E02 Front End: Lexer and Parser](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.3 Generic code |
| Story | US-02.1: as a Keel programmer, I want clear syntax errors that point at the exact token, so that I fix typos instantly |
| Depends on | [KEEL-027](../E03-semantics/KEEL-027-generics-and-monomorphization.md) |
| Status | Done |

## Summary

The parser splits a `>>` that closes two levels of type arguments (`Option<Option<u32>>`), but not a `>=` that closes one and starts an expression body: `fn f() -> Option<u32>= None` is P0002 "expected `,` or `>`, found `>=`". Found in KEEL-027, whose generic signatures make it common (`-> Pair<T, U>= Pair { ... }`); keel-fmt(1) always writes the space, so only hand-written code meets it.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-syntax(7)](../../manual/keel-syntax.7.md)

## Subtasks

- [x] Manual first: keel-syntax(7) TYPES, how `>`, `>>`, `>=` and `>>=` close type arguments
- [x] `close_angle` splits `>=` (and `>>=`) as it splits `>>`, leaving the `=` (or `>=`) to the caller
- [x] Regression tests in signatures, `let` annotations and `::<>`
- [x] Update `living/DEVLOG.md` and `living/CHANGELOG.md`

## Acceptance criteria

- `fn f() -> Option<u32>= None` and `let x: Option<Option<u8>>= None` parse; a comparison `a >= b` is unchanged
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done.

- **Acceptance:** `fn f() -> Option<u32>= None` and `let x: Option<Option<u8>>= None` parse (`regress/parse/close-angle.kl`, which also has `const`, `-> Pair<T, T>=`, `::<Option<Option<u8>>>` and `a >= b`, `a >> 1`, `s >>= 1` unchanged).
- **Design:** architecture 03 section 3. `close_angle` splits the token and keeps its rest beside the stream (`rest_`), so the lexer's tokens and newline table are untouched. This replaced `pending_gt_`, which handled `>>` only. `bump()` now returns a copy.
- **Errors unchanged:** `>>` and `>>=` with one level open are P0002 at the token, one message each; a `>=` whose `=` cannot follow is the caller's error, at the `=` (`close-angle-errors.kl`).
- **Mutation:** 11 mutants of the split, all caught. A8 (a break inside a token) and A10 (the argument loop stopping at `>=`) survived the first run; a `let` with a newline before its `>=` and an empty `<>=` were added for them.

