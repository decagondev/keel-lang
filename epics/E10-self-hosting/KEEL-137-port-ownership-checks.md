---
title: "KEEL-137: Port the ownership checks"
section: tickets
summary: "Moves, borrows, aliasing and drops in Keel, diffed against the C++ checks' diagnostics and drop plan."
---

# KEEL-137: Port the ownership checks

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-138](KEEL-138-port-lowering-to-hir.md) |
| Status | Todo |

## Summary

The ownership checks in Keel: moves, borrows with second-class references, aliasing, drop checking and drop elaboration (compiler/own, about 4,800 lines of C++). Diffed against the C++ checks' diagnostics and the drops they insert. Split from KEEL-113 on 2026-12-01.

## Manual first

Internal component with no user-facing manual page. Update docs/architecture/13-bootstrap.md instead.

## Subtasks

- [x] The KIR: own.cpp's lowering and dump, diffed (`selfhost/kir-diff.ktest`)
- [x] Moves and initialisation: moves.cpp, and the spans its diagnostics point at, diffed (`selfhost/own-diff.ktest`)
- [ ] Borrows and aliasing: borrows.cpp diffed (`selfhost/own-diff.ktest`); aliasing.cpp next
- [ ] Drop checking and elaboration
- [ ] Differential tests with mutations
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Identical diagnostics and drop plans on the corpus and on mutated files
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
