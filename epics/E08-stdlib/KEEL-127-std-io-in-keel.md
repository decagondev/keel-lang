---
title: "KEEL-127: std.io in Keel, and standard input"
section: tickets
summary: "Move std.io from the compiler's W1 built-ins to std/io.kl over the runtime, and add read_line."
---

# KEEL-127: std.io in Keel, and standard input

| Field | Value |
|---|---|
| Epic | [E08: Standard Library](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.3 Self-host the back end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md) |
| Status | Todo |

## Summary

Move std.io from the compiler's W1 built-ins to std/io.kl over the runtime, and add read_line. Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

## Manual first

std.io(3): mark read_line available and drop the W1 note.

## Subtasks

- [ ] std/io.kl: print, println, eprintln and the number printers as Keel over `extern "C"` to keel_write
- [ ] read_line over a new runtime read, with its contract
- [ ] Remove the built-in path (types/builtins.h, the HIR Builtin nodes for std.io, cgen's keel_std_io_*) once nothing uses it
- [ ] Keep every std.io test's output byte for byte
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `io.read_line` reads a line into a buffer, with `n <= buf.len` proven
- No program's output changes (the run tests and goldens stay as they are)
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
