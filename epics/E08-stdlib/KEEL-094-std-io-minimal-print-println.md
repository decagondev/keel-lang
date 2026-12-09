---
title: "KEEL-094: std.io minimal: print/println"
section: tickets
summary: "Smallest possible hosted output: `io.print(s)` and `io.println(s)` over the rt write shim."
---

# KEEL-094: std.io minimal: print/println

| Field | Value |
|---|---|
| Epic | [E08 Standard Library](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.5 Run it |
| Story | US-08.3: as a Keel programmer, I want strings, parsing and I/O, so that I can write real CLI tools |
| Depends on | [KEEL-054](../E05-backend/KEEL-054-cc-invocation-hosted-rt-shim-keel-build-run.md) |
| Status | Done |

## Summary

Smallest possible hosted output: `io.print(s)` and `io.println(s)` over the rt write shim.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [std.io(3)](../../manual/std.io.3.md)

## Subtasks

- [x] Manual first: std.io(3) (print/println only)
- [x] Trusted extern to keel_write (built in for W1: see Outcome)
- [x] Prelude-free import `use std.io`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- hello.kl prints
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:** std.io(3) was updated. It covers print, println, eprintln, and print/println for `u64` and `i64`.
- **Deviation:** the functions are built in for W1, not a trusted extern. `extern` and `trusted` are W5 (KEEL-080, KEEL-081). The type checker knows `std.io`'s functions (compiler/types/src/builtins.h), lowering makes an HIR `Builtin`, and the C backend calls the shim. When `extern` lands, std.io becomes Keel source over `keel_write`, and programs do not change.
- **Prelude-free import:** nothing is in scope without `use std.io`. Without it, N0001's help says to add the import (`tests/regress/resolve/missing-use.ktest`).
- **Acceptance:** `examples/hello.kl` prints (`smoke/run/hello.ktest`), `tests/run/io.kl` covers every stdout function at the `u64`/`i64` extremes under the whole C matrix, and `smoke/run/eprintln.ktest` covers stderr.
