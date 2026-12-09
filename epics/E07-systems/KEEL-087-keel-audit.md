---
title: "KEEL-087: keel audit"
section: tickets
summary: "Report all trusted code, assumes, externs; trusted-ratio threshold for CI."
---

# KEEL-087: keel audit

| Field | Value |
|---|---|
| Epic | [E07 Systems Layer](README.md) |
| Wave | W5 Systems Layer |
| Slice | S5.4 Boot |
| Story | US-07.2: as an auditor, I want a report of everything trusted, so that I know exactly what to review |
| Depends on | [KEEL-080](KEEL-080-trusted-fn-trusted-blocks-assume-raw-pointers.md) |
| Status | Done |

## Summary

Report all trusted code, assumes, externs; trusted-ratio threshold for CI.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-audit(1)](../../manual/keel-audit.1.md)

## Subtasks

- [x] Manual first: keel-audit(1)
- [x] Collector over HIR
- [x] Human and JSON output
- [x] --max-trusted threshold
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- std reports < 5% trusted lines
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-24. **std reports 4.6% trusted lines** (49 of 1072 code lines), held under 5% by `regress/audit/std.ktest` with `keel audit --std --max-trusted 5`.

- **`keel audit`** lists trusted fns, trusted blocks, assumes, extern fns, std.mmio `at` calls and std's trusted structs, each with its place and code lines. Then the program's ratio, and std's.
- **The collector is over the AST and the resolution,** not the HIR as the subtask says: HIR lacks uninstantiated generics, which an audit must still list.
- **Output:** text, or `--json`. `--max-trusted <p>` exits 1 above `p`.
- **Compiler-written C:** std's bodyless trusted functions are marked compiler-written, and their C (221 lines) is reported in no ratio.
- **21 mutants:** 20 caught, 1 equivalent (A5; see the DEVLOG).
- **Not done here:** `@may_diverge`, which keel-audit(1) will list when it exists.
