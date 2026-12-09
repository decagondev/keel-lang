---
title: "KEEL-133: Threads and a clock for hosted programs"
section: tickets
summary: "Spawn and join threads, and read a monotonic clock, so the self-hosted prover can solve in parallel and report timings."
---

# KEEL-133: Threads and a clock for hosted programs

| Field | Value |
|---|---|
| Epic | [E11: Concurrency, Effects and Kernel](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.4 Retire C++ |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-110](../E10-self-hosting/KEEL-110-self-hosting-gap-audit.md), [KEEL-121](KEEL-121-atomics.md) |
| Status | Todo |

## Summary

Spawn and join threads, and read a monotonic clock, so the self-hosted prover can solve in parallel and report timings. Found by the self-hosting gap audit (KEEL-110, docs/architecture/13-bootstrap.md section 6).

## Manual first

std.thread(3) and std.time(3), new pages.

## Subtasks

- [ ] std.thread: spawn a function with its own data, join it; data moved in, results moved out
- [ ] std.time: a monotonic clock in nanoseconds
- [ ] The proof story: threads share nothing unless through std.sync (W8)
- [ ] Until then the self-hosted compiler proves on one thread
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- The ported prover runs obligations on N threads and prints the same as with one
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
