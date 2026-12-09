---
title: "KEEL-056: C backend: loops, arrays, slices"
section: tickets
summary: "While loops, array structs, slice fat pointers, indexing without checks (proven)."
---

# KEEL-056: C backend: loops, arrays, slices

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.1 Loops and arrays compile |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-053](KEEL-053-c-backend-functions-integers-control-flow.md), [KEEL-024](../E03-semantics/KEEL-024-types-arrays-slices-ranges-for-desugaring.md) |
| Status | Done |

## Summary

While loops, array structs, slice fat pointers, indexing without checks (proven).

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] while/break/continue emission
- [x] Array wrapper structs
- [x] Slice struct and coercions
- [x] Index emission
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- W2 examples run with correct output
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **while/break/continue emission:**
  - `for (;;) { <condition's statements>; if (!(c)) break; <body>; <step> }`
  - `continue` runs a `for`'s step first
  - the inclusive form stops before it could wrap (`0u8..=255` runs 256 times)
- **Array wrapper structs:** `keel_arrN_T { T v[n]; }`, generated on demand with elements first. `[T; 0]` holds one unused element. `[a, b]` is a compound literal, and `[x; n]` evaluates `x` once.
- **Slice struct and coercions:**
  - `keel_slice_T { T* ptr; uint64_t len; }`, one struct for `&[T]` and `&mut [T]`
  - `&[T; n]` becomes `&[T]` at every typed slot (arguments, `let`, assignment, `return`, block and branch values)
  - slicing `a..b` and `a..=b` of arrays, slices and `str`
- **Index emission:**
  - `.v[i]` and `.ptr[i]` through any number of references, unchecked (V0004 proves them)
  - `.len`
  - assignment and `op=` through an index or `*p`, with the place evaluated once
- **Deviations from docs/architecture/09-codegen.md section 3**, recorded in its section 8:
  - `T*`, not `const T*`
  - `uint64_t`, not `size_t`
  - no `restrict` until the ownership checker (W4)
- **Acceptance:** `examples/sum.kl` prints 55 and `examples/max_of.kl` prints 42 under gcc and clang at -O1 and -O2 and under ASan+UBSan, all `-Werror -pedantic`.
    - Pinned by `tests/run/unproven/sum.ktest` and `max_of.ktest`. KEEL-036 proved sum.kl, so its test is now `tests/run/sum.ktest`, through `keel run`.
  - They run unproven, through `%{cgendump}`, until KEEL-036 and KEEL-037 prove them. Then they move to `keel run`.
  - `binary_search.kl` needs `Option` and `match` (W3, KEEL-057).
- **Tests:**
  - unit tests for each shape
  - `tests/run/unproven/{loops,arrays,slices}.kl` through the matrix
  - mutations L1 to L4 and A1 to A11, all caught except A11, which is equivalent
- **CHANGELOG:** nothing user-visible yet. `keel build` still needs a proof, so these programs are not buildable by users until KEEL-036 and KEEL-037. The CHANGELOG entry comes with them.
