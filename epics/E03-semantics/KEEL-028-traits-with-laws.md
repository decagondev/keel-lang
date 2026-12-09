---
title: "KEEL-028: Traits with laws"
section: tickets
summary: "Small traits with method signatures, contracts and laws; impls must prove trait laws (T0020 when missing)."
---

# KEEL-028: Traits with laws

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W4 Ownership and Generics |
| Slice | S4.3 Generic code |
| Story | US-03.3: as a library author, I want generics and traits with laws, so that I can write verified reusable code |
| Depends on | [KEEL-027](KEEL-027-generics-and-monomorphization.md), [KEEL-041](../E04-verification/KEEL-041-spec-fn-laws-lemmas-ghost-code-opacity.md) |
| Status | Done |

## Summary

Small traits with method signatures, contracts and laws; impls must prove trait laws (T0020 when missing).

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-generics(7)](../../manual/keel-generics.7.md)

## Subtasks

- [x] Trait declarations
- [x] impl Trait for T
- [x] Trait laws become obligations per impl
- [x] Generic code may assume trait laws
- [x] Core traits: Eq, Ord, Copy, Drop
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ord law for u32 impl is proven
- Generic code uses antisymmetry
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done.

- **Acceptance:** the laws of std's `Ord for u32` (antisymmetric, transitive, consistent) are proven in a program that uses it, and `before<T: Ord>` at u32 and at a user `Version` uses antisymmetry (`ensures result == (b > a)` for `a < b`): `proofs/must_pass/traits.kl`, 34 obligations.
- **Decided 2026-11-21:**
  - `eq` is a method with laws, not identity. `==` in contracts stays identity.
  - Minimal traits: no generic traits, default bodies, associated types or generic impls yet.
  - Eq and Ord now, in the new std.core, for every integer type and `bool`; Drop declared only; Copy structural; Hash and Default with the collections.
- **Design:** architecture 05 section 7e, 06 section 11, 07 section 22. Laws are proven per impl and then facts everywhere, about the values of the pure functions they name. A pure call's result is that value, so laws apply at call sites. std's impls are proven only when used.
- **Found:** BUG-0040, fixed: two methods of the same name on different types had one C name (older than traits).
- **Mutation:** 25 mutants over the type checker, lowering, VC, backend and parser, all caught. T1, T2 (message-only), L2 (an impl's `decreases`) and L6, L7, L9 (`!=`, `<=`, `>=`) survived the first run; `traits-messages.ktest`, a recursive impl method and the operator checks in `run/traits.kl` and `must_pass/traits.kl` were added for them.

