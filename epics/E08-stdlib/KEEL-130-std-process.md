---
title: "KEEL-130: std.process: commands and the environment"
section: tickets
summary: "Run a command, wait for it, capture its output and status; read environment variables."
---

# KEEL-130: std.process: commands and the environment

| Field | Value |
|---|---|
| Epic | [E08: Standard Library](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.3 Self-host the back end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md) |
| Status | Todo |

## Summary

Run a command, wait for it, capture its output and status; read environment variables. Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

## Manual first

std.process(3), a new page.

## Subtasks

- [ ] `run(program, args) -> Result<Output, ProcessError>` with stdout, stderr and status, over posix_spawn in the runtime
- [ ] `env(name) -> Option<StrBuf>` (UTF-8 checked, as arguments are)
- [ ] No shell: arguments are passed as they are
- [ ] Hosted only
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- The driver's C compiler call can be written with it
- A missing program is an error, not a panic
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
