---
title: "KEEL-090: std.core, std.option, std.result"
section: tickets
summary: "Primitive constants and methods, Ordering, Option, Result with full contracts."
---

# KEEL-090: std.core, std.option, std.result

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W3 Data and Laws |
| Slice | S3.3 Modules and core std |
| Story | US-08.1: as a Keel programmer, I want every std function to carry a contract, so that I never read std source to know what it does |
| Depends on | [KEEL-041](../E04-verification/KEEL-041-spec-fn-laws-lemmas-ghost-code-opacity.md), [KEEL-025](../E03-semantics/KEEL-025-modules-use-pub-multi-file-prelude.md) |
| Status | Done |

## Summary

Primitive constants and methods, Ordering, Option, Result with full contracts.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.core(3)](../../manual/std.core.3.md)
- [std.option(3)](../../manual/std.option.3.md)
- [std.result(3)](../../manual/std.result.3.md)

## Subtasks

- [x] Manual first for all three
- [x] Implement in Keel
- [x] Prove all contracts
- [x] Prelude wiring
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- 0 trusted lines; all proven
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done in W3 with the project lead's scope: generics for the prelude only.

- std.option(3) and std.result(3) are implemented in Keel (`std/option.kl`, `std/result.kl`), every contract exact and proven, 0 trusted lines, and loaded into every program (PRELUDE-001).
- Generic `impl` and `fn` in std modules, monomorphized (GEN-001).
- **Moved to W4 (KEEL-027 generics, KEEL-028 traits):** std.core's primitive methods that need traits or bounds, Ordering's methods, `min`/`max` over `T: Ord`, and user-written generic code. std.core(3) marks them.
- Mutation testing: 14 of 15 caught; the survivor (T0001 for an uninferrable type argument) is unreachable until user generics exist.
- **Not done here:** `?`, which KEEL-026 had left to this ticket. Found in KEEL-070; moved to KEEL-027.
