---
title: "KEEL-116: Bootstrap seed and C++ retirement"
section: tickets
summary: "Commit seed C; build from scratch with cc + Z3 only; retire C++ after one stable release."
---

# KEEL-116: Bootstrap seed and C++ retirement

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.4 Retire C++ |
| Story | US-10.2: as a packager, I want a C bootstrap seed, so that Keel builds anywhere with just cc and Z3 |
| Depends on | [KEEL-115](KEEL-115-port-c-backend-and-driver-reach-fixed-point.md) |
| Status | Todo |

## Summary

Commit seed C; build from scratch with cc + Z3 only; retire C++ after one stable release.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-build(1)](../../manual/keel-build.1.md)

## Subtasks

- [ ] seed/ generation script
- [ ] Bootstrap CI from seed
- [ ] ADR: retire C++
- [ ] Archive compiler/ (C++)
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Clean machine builds keel from seed
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
