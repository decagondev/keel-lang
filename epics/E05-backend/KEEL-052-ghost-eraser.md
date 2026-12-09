---
title: "KEEL-052: Ghost eraser"
section: tickets
summary: "Remove spec/ghost nodes after proving; validator ensures no residue."
---

# KEEL-052: Ghost eraser

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.5 Run it |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-023](../E03-semantics/KEEL-023-hir-and-hir-validator.md) |
| Status | Done |

## Summary

Remove spec/ghost nodes after proving; validator ensures no residue.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Eraser pass
- [x] Exec-only validator
- [x] Debug dump `--dump-exec`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- No contract appears in emitted C
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: erased HIR has no spec/ghost nodes

## Outcome

- **Eraser pass:** `keel::erase::erase()` (compiler/erase) removes spec fns, lemmas, contracts, `assert`, ghost lets and locals, and every spec or ghost expression, and keeps each exec function in source order. It runs as the Erase pass after Prove.
- **Exec-only validator:** `residue()` lists anything left, independently of the eraser. The pass makes residue an internal error (exit 3), so it runs in every build.
- **Debug dump:** `keel check --dump-exec`.
- **Acceptance:** no contract reaches the C. The codegen golden `tests/regress/cgen/add.ktest` is built from a function with `requires` and `ensures`.
- **Law:** ERASE-001 at Property (10k per build, 100k before merge), plus mutations E1 to E8, all caught.
