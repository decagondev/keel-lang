---
title: "KEEL-057: C backend: structs, enums, match"
section: tickets
summary: "Struct typedefs, tagged unions, switch-based match."
---

# KEEL-057: C backend: structs, enums, match

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.4 Run data programs |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-056](KEEL-056-c-backend-loops-arrays-slices.md), [KEEL-026](../E03-semantics/KEEL-026-types-structs-enums-match-refinements.md) |
| Status | Done |

## Summary

Struct typedefs, tagged unions, switch-based match.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Struct emission
- [x] Enum tagged unions (monomorphized)
- [x] match → switch
- [x] Struct by-value passing
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ring buffer runs and matches expected output
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done. Structs, enums (monomorphized per instance) and `match` compile to readable C (architecture 09 §10); structs and enums pass by value.

- **Deviation:** `match` is an if-chain with a `goto` to its end, not a `switch`: arms have guards and nested patterns, and a Keel `break` in an arm must reach its loop. gcc and clang build a jump table from the chain at -O1.
- **Acceptance:** `tests/run/ring.kl`, the ring buffer with a `main`, proves and prints the expected output under every configuration of the C matrix (CG-002, CG-003). `examples/ring.kl`'s own `test` block runs with KEEL-060.
- **Found on the way:** `&mut s.f` arguments made all of `s` unknown in proofs; they now write that field back (DATA-003).
- Mutation testing: 23 of 24 caught, one equivalent.
