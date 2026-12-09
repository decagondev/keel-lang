---
title: "KEEL-054: cc invocation, hosted rt shim, keel build/run"
section: tickets
summary: "Drive the C compiler, link rt/keel_rt.c, and implement `keel build` and `keel run`."
---

# KEEL-054: cc invocation, hosted rt shim, keel build/run

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.5 Run it |
| Story | US-05.1: as a Keel programmer, I want `keel run` to build and execute my program, so that I get a working binary in one step |
| Depends on | [KEEL-053](KEEL-053-c-backend-functions-integers-control-flow.md) |
| Status | Done |

## Summary

Drive the C compiler, link rt/keel_rt.c, and implement `keel build` and `keel run`.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-build(1)](../../manual/keel-build.1.md)
- [keel-run(1)](../../manual/keel-run.1.md)

## Subtasks

- [x] Manual first: keel-build(1), keel-run(1)
- [x] CC selection
- [x] Build dir layout .keel/build
- [x] rt hosted shim: main glue, panic, write
- [x] C0001 handling
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `keel run examples/hello.kl` prints hello
- `keel run examples/add.kl` works
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Smoke: hello and add run in CI

## Outcome

- **Manual first:** keel-build(1) and keel-run(1) were updated before code. They cover the build layout, options, exit codes and the new C0002 (also in keel-errors(7)).
- **CC selection:** `$CC`, then `cc`. `keel.toml`'s `build.cc` comes with KEEL-055 (W2), and the manual says so.
- **Build dir layout:** `.keel/build/c/<name>.c` beside `keel_rt.h` and `keel_rt.c`, and the binary at `.keel/build/<name>` (or `-o`). `--emit c` stops after writing the C.
- **rt hosted shim:** `rt/keel_rt.{h,c}`, with `main` glue that passes the arguments on, `keel_write` and panic. It is embedded in `keel` at configure time.
- **Errors:**
  - C0001: the C compiler failed. Exit 4, with the command and its output. Tested with a fake `cc`.
  - C0002: no `fn main`.
  - Refused options name their wave: `--target` other than native (W5), `--paranoid` (W2).
- **Acceptance:**
  - `keel run examples/hello.kl` prints hello.
  - `keel run examples/add.kl` works.
  - Both are smoke tests (`smoke/run/hello.ktest`, `smoke/run/add.ktest`), with arguments and build errors alongside.
- **Mutations:** B1 to B7, all caught.
