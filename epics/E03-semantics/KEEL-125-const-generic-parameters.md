---
title: "KEEL-125: Const generic parameters"
section: tickets
summary: "`struct Buf<const N: usize>` and `fn f<const N: usize>`: array lengths from a parameter, checked once and proven per value."
---

# KEEL-125: Const generic parameters

| Field | Value |
|---|---|
| Epic | [E03 Semantic Analysis](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.2 Hardware control |
| Story | US-03.3: as a library author, I want generics and traits with laws, so that I can write verified reusable code |
| Depends on | [KEEL-027](KEEL-027-generics-and-monomorphization.md) |
| Status | Done |

## Summary

`struct Buf<const N: usize> { data: [u8; N], len: usize } invariant len <= N`, and functions generic over a length. Split from KEEL-027, which does type parameters only (decided 2026-11-21): until this ticket, `const` in a parameter list is P0002.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-generics(7)](../../manual/keel-generics.7.md)

## Subtasks

- [x] Manual first: keel-generics(7) GENERIC FUNCTIONS AND TYPES, const parameters
- [x] Parse `const N: usize` (now P0002), and const arguments (`Buf<64>`, `f::<64>()`)
- [x] Type-check: an array length may name a const parameter; inference from array arguments
- [x] Monomorphize per value; the instance label shows it (`Buf<64>`)
- [x] Prove per value: `N` is the instance's literal in the VC
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- The manual's `Buf<const N: usize>` checks, proves and runs at two lengths
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-25. **The manual's `Buf<const N: usize>` checks, proves (21 obligations) and runs at 2 and 64** (keel-generics(7) Const parameters, tested by the manual's examples). `run/const-generics.kl` runs it through every compiler and sanitizer configuration.

- **Decided with the project lead:** `usize` only; an array length is a literal, a `const` or a const parameter on its own (`N + 1` comes later); a const argument is a number, a `usize` const or a const parameter; on fns, structs, enums and impls.
- **A length is a type:** `TypeKind::Const`, and every array's `params[1]`. Instances, inference (`[T; N]` against `[u32; 3]`) and substitution needed no special case.
- **Per value:** each instance's `N` is a `usize` literal, in code and in its proof. cgen names instances `Buf_64`.
- **Found and fixed on the way: BUG-0054.** A generic struct's invariant never proved, whatever its parameters, because it was checked against the generic type's fields. Invariants are now lowered per instance.
- **Instance types at any depth:** field and payload types of instances are now substituted at any depth for the VC and cgen (`TypeTable::substituted`, `hir::close_instances`). They used to be substituted only at the top.
- **Mutation testing:** 28 mutants: 27 caught, 1 equivalent (L4); two more found dead code, removed (see the DEVLOG).
- **Not done here:** arithmetic in lengths (`[u8; N + 1]`), const parameters of other types, and generic traits.
