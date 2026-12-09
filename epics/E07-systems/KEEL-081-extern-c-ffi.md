---
title: "KEEL-081: extern C FFI"
section: tickets
summary: "Declare and call C functions with optional contracts; export Keel functions to C."
---

# KEEL-081: extern "C" FFI

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.1 Trusted boundary |
| Story | US-07.1: as an OS engineer, I want inline asm, MMIO and exact layouts, so that I can write drivers and kernels |
| Depends on | [KEEL-080](KEEL-080-trusted-fn-trusted-blocks-assume-raw-pointers.md) |
| Status | Done |

## Summary

Declare and call C functions with optional contracts; export Keel functions to C.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-trusted(7)](../../manual/keel-trusted.7.md)

## Subtasks

- [x] extern declarations
- [x] C ABI type mapping
- [x] @export
- [x] Example calling libc `write`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- FFI example runs
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-23. **The FFI example runs:** keel-trusted(7)'s `write` example prints through libc (`run W5`), and `run/extern.kl` calls `write`, `strlen` and `abs` across the whole C matrix, sanitizers included.

- **`extern "C" fn`:**
  - It is a C function declared by its symbol, with an optional contract: callers prove its `requires` and assume its `ensures`.
  - It counts as a writer for KEEL-080's pointer rule.
  - In C it is a prototype bound by asm label (`KEEL_SYM`), so headers never conflict.
- **`@export("name")`:** C calls a wrapper that checks each `requires` at run time in every build mode (exit 101 when broken). Each such `requires` must be runnable (T0001). Keel's own calls skip it.
- **The C ABI:** integers, `bool`, raw pointers to those, and `()` as a result. `...` is P0002.
- **Attributes:** parsed on every item. `@export` is the only meaning so far; listed future attributes are T0001 "not available yet", others "unknown attribute".
- **Decided with the project lead:**
  - general attribute syntax with `@export` only;
  - scalars and raw pointers as the ABI;
  - export `requires` checked at entry;
  - no variadics.
- **Tests:**
  - `run/extern.kl`, `run/export-from-c.ktest` (a C file calling an export) and `run/extern-requires.ktest`;
  - `proofs/must_pass/extern.kl` and `proofs/must_fail/extern-soundness.kl` (6 traps);
  - `regress/types/data/extern.kl` (28 refusals), `export-requires.kl`, `extern-messages.ktest` and `regress/parse/extern-variadic.kl`;
  - a fmt unit test.
  - Mutation testing: 28 mutants, all caught.
- **Ledger:** FFI-001 to FFI-005.
- **Not done here:**
  - linking C sources from `keel build` (a C caller is built beside `--emit c` output for now);
  - `@export` on consts and `@repr(C)` structs in signatures (KEEL-083);
  - freestanding entry points (KEEL-084).
