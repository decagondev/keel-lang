---
title: "KEEL-115: Port C backend and driver; reach fixed point"
section: tickets
summary: "Complete compiler in Keel; stage2 == stage3."
---

# KEEL-115: Port C backend and driver; reach fixed point

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.3 Self-host the back end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-114](KEEL-114-port-vc-gen-and-z3-ffi.md), [KEEL-127](../E08-stdlib/KEEL-127-std-io-in-keel.md), [KEEL-130](../E08-stdlib/KEEL-130-std-process.md) |
| Status | Todo |

## Summary

Complete compiler in Keel; stage2 == stage3.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [ ] Port backend
- [ ] Port driver
- [ ] Fixed-point CI job
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- stage2 and stage3 emit identical C
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: fixed point
