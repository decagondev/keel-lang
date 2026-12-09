---
title: "KEEL-114: Port VC gen and Z3 FFI"
section: tickets
summary: "VC generation and solver binding in Keel."
---

# KEEL-114: Port VC gen and Z3 FFI

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.3 Self-host the back end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-137](KEEL-137-port-ownership-checks.md), [KEEL-131](../E03-semantics/KEEL-131-function-types.md) |
| Status | Todo |

## Summary

VC generation and solver binding in Keel.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [ ] Z3 C API externs
- [ ] logic IR in Keel
- [ ] VC gen port
- [ ] Differential: identical normalized SMT-LIB
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Same verdicts on all proof corpora
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
