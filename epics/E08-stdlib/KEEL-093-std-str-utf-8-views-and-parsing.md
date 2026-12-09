---
title: "KEEL-093: std.str: UTF-8 views and parsing"
section: tickets
summary: "str as validated &[u8], iteration by bytes and code points, parse_u32/parse_i64 proven correct."
---

# KEEL-093: std.str: UTF-8 views and parsing

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.2 Std for real programs |
| Story | US-08.3: as a Keel programmer, I want strings, parsing and I/O, so that I can write real CLI tools |
| Depends on | [KEEL-074](../E06-ownership/KEEL-074-alloc-box-vec.md), [KEEL-092](KEEL-092-std-slice-verified-algorithms.md) |
| Status | Done |

## Summary

str as validated &[u8], iteration by bytes and code points, parse_u32/parse_i64 proven correct.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.str(3)](../../manual/std.str.3.md)

## Subtasks

- [x] Manual first
- [x] UTF-8 validity spec fn
- [x] Splitting, trimming, find
- [x] Number parsing with proofs
- [x] StrBuf on Vec<u8>
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- parse_u32 proven to match the spec of decimal notation
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done on 2026-11-26. The project lead's decisions:
- the prover knows a `str`'s bytes and the UTF-8 law;
- slices are proven at character boundaries;
- code points are reached by index stepping;
- `parse_i64` takes an optional `-` only.

**What was built:**
- **The verifier sees a `str` as its bytes.** Literals are facts, every `str` satisfies std.str's own `utf8`, and `is_boundary` is tied to the new V0016, which proves both ends of a slice. `--paranoid` checks them at run time.
- **std/str.kl is proven Keel**, about 730 lines and 300 obligations. It has UTF-8 specifications and induction lemmas (`at_lead`, `sliced`); comparison, search, trimming, characters and `from_utf8`; the three parse functions; and `StrBuf`. The only trusted functions are the views `bytes` and `unchecked`.
- **Acceptance:** examples/parse_u32.kl proves against `decimal_value` (`proofs/examples.ktest`), and so do std.str's own `parse_u32`, `parse_u64` and `parse_i64`.
- **Around it:**
  - `use std.str` keeps `str` a type;
  - O0006 treats a `str` as a reference;
  - counterexamples show strings as literals;
  - keel lsp no longer re-proves std's own functions (LSP-007);
  - BUG-0058 and BUG-0059 are fixed, and BUG-0060, a keel fmt layout weakness, is recorded.
- **Tests:**
  - `proofs/must_pass/str.kl`;
  - `proofs/must_fail/V0016-str-boundary.kl` and `str-spec-slice.kl`;
  - `run/str.kl`, on every compiler, level and sanitizer;
  - `run/paranoid-str.ktest` and `regress/prove/str-counterexample.ktest`;
  - the O0006 cases;
  - a unit test of the LSP's filter.
- **Mutation:** 25 mutants of the verifier, the C backend, types, ownership, the HIR validator, the LSP filter and std.str itself, all caught.

