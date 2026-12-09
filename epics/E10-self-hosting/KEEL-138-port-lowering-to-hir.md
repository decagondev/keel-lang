---
title: "KEEL-138: Port lowering to HIR"
section: tickets
summary: "HIR and lowering to it in Keel, diffed against `keel check --dump-hir`."
---

# KEEL-138: Port lowering to HIR

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-136](KEEL-136-port-type-checker.md) |
| Status | Done |

## Summary

The HIR in Keel and lowering a checked program to it: names to locals and items, `for` and compound assignment desugared, chains bound once, method calls made plain, generic instances, the ADT descriptions (compiler/types/src/lower.cpp and compiler/hir, about 4,700 lines of C++). Diffed against `keel check --dump-hir` on every program that checks clean. Split from KEEL-136 on 2026-12-02 (project lead).

## Decisions (2026-12-05, project lead)

- The reference is `keel check --dump-hir` as it is: `keelc hir` prints `hir::dump`'s format exactly.
- compiler/hir/src/validate.cpp (the HIR's own invariants) is not ported here: it goes with the back end (S7.3), which consumes it.

## Manual first

Internal component with no user-facing manual page. Update docs/architecture/13-bootstrap.md instead.

## Subtasks

- [x] HIR in Keel, and its dump in `hir::dump`'s format
- [x] Lowering: items, expressions, statements, patterns, desugarings, instances
- [x] `keelc hir`, a diff stage against `--dump-hir`, with mutations and a bench gate
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Identical HIR dumps on the corpus and on mutated files that check clean
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-12-05.

- **keelc's lowering:** `keelc/src/hir.kl` (the HIR and its dump) and `lower.kl` (lowering, function for function with lower.cpp), about 3,000 lines of Keel, every obligation proven and nothing trusted. `keelc hir --std DIR FILE` prints what `keel check --dump-hir` prints, and nothing for a program with errors. Lowering's own checks (static assertions, an export's `requires`, layouts in generic instances, instance depth) are ported with it.
- **The differential:** `selfhost/hir-diff.ktest` finds 0 differences on 2,349 programs, 71 fixed inputs (lexdiff.py HIR_EDGES, with the earlier stages') and 2,000 seeded edits. `selfhost/lex-diff-control.ktest` shows the hir stage is not vacuous.
- **Speed:** 0.75x the time of `keel check --dump-hir`; the bench lane gates it at 2x (SELF-011).
- **Bugs found in the C++ dump, fixed:** BUG-0082, inline asm threw; BUG-0083, a test block or `const _ = assert(...)` stopped the dump.
- **Found in keelc, fixed:** BUG-0084, its resolver reported a `use` repeated in a trait or impl as defined twice (since KEEL-113).
- **Mutations:** 12 of 13 caught. L7 (the instance depth limit off by one) needed two new inputs, chains 31 and 32 deep. L5 (an `assume` not ghost) survives because statement modes are not in the dump; with a `trusted` block's flag, it is left for HIR validation in S7.3.
- **Next:** KEEL-137, the ownership checks, which read this HIR.
