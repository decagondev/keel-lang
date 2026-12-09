---
title: "KEEL-033: Safety obligations: overflow, division, casts, shifts"
section: tickets
summary: "defined(e) obligations for every machine operation; wrapping operators exempt."
---

# KEEL-033: Safety obligations: overflow, division, casts, shifts

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.4 Prove safety |
| Story | US-04.2: as a Keel programmer, I want overflow, bounds and division checked by proof, so that my code has no undefined behaviour and no run-time checks |
| Depends on | [KEEL-032](KEEL-032-vc-generation-straight-line-code-requires-ensure.md) |
| Status | Done |

## Summary

defined(e) obligations for every machine operation; wrapping operators exempt.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-arith(7)](../../manual/keel-arith.7.md)

## Subtasks

- [x] Overflow per operator and type
- [x] Division/remainder by zero (and MIN/-1)
- [x] Narrowing cast ranges
- [x] Shift amount range
- [x] Wrapping op encoding (mod 2^n)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Removing `requires` from add gives V0003
- Each V-code in this ticket has a must_fail test
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Corpus: must_fail per obligation kind

## Outcome

- **Manual first:** keel-arith(7) (wrapping as exact `mod 2^n` with signed read-back, truncating division as the prover uses it, unchecked division in specs, the approximate model of bitwise operators).
- **Overflow per operator and type:** `+ - *` and unary `-` in exec code fit their type (V0003). The detail names the type and operation ("u32 addition may overflow").
- **Division/remainder by zero (and MIN/-1):** V0009, with signed types also ruling out `MIN / -1`.
- **Narrowing cast ranges:** V0010 for every exec `as` to a machine type. Widening ones are proven trivially.
- **Shift amount range:** V0015, `0 <= n < bits`. Shift and bitwise results are any value of their type (exact with `@bitvector`, W2).
- **Wrapping op encoding (mod 2^n):** exact, so contracts can state wrapping results (`255u8 +% 1 == 0`, `127i8 +% 1 == -128`).
- **Acceptance:** removing `requires` from `add` gives V0003 (`examples/overflow_bug.kl`, and `tests/proofs/must_fail/V0003-overflow.kl`). Each V code here has a must_fail test (V0003, V0009, V0010, V0015).
