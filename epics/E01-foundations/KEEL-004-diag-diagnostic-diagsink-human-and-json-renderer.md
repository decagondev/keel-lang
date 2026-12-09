---
title: "KEEL-004: diag/: Diagnostic, DiagSink, Human and JSON renderers"
section: tickets
summary: "Diagnostics engine with stable codes, deterministic ordering, coloured human output and JSON lines."
---

# KEEL-004: diag/: Diagnostic, DiagSink, Human and JSON renderers

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.2 Foundation libraries |
| Story | US-04.4: as an AI agent, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop |
| Depends on | [KEEL-003](KEEL-003-support-arena-interner-span-sourcemap-result.md) |
| Status | **Done** (2026-11-17) |

## Summary

Diagnostics engine with stable codes, deterministic ordering, coloured human output and JSON lines.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-diagnostics(5)](../../manual/keel-diagnostics.5.md)
- [keel-errors(7)](../../manual/keel-errors.7.md)

## Subtasks

- [x] Write keel-diagnostics(5) first (JSON schema v1)
- [x] Diagnostic struct, Code registry with one table of all codes
- [x] CollectingSink, sorting
- [x] HumanRenderer with caret underlines and colour on TTY
- [x] JsonRenderer, schema line
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Manual first:** keel-diagnostics(5) is now the full contract: header, diagnostic and summary lines, field presence rules, encoding guarantees, ordering and dedup, and the human layout. There is a machine-checkable [JSON Schema](../../manual/keel-diagnostics.schema.json). keel-errors(7) is unchanged, and the code table is generated from it and kept in sync by DIAG-003.
- **Golden tests for human output:** `diag_golden_human` and `diag_golden_color`, plus `diag_golden_json`. Each was reviewed line by line before being accepted, and that review found BUG-0007.
- **JSON validates against the schema:** `diag_json_matches_schema` (fixture) and `diag_random_bytes_match_schema` (3,200 diagnostics built from random bytes) check output with Python `jsonschema` against the schema file itself.
- **Laws:** DIAG-001, 002, 004 and 005 run as RapidCheck properties (10k cases each). DIAG-003 is the code table vs keel-errors(7). DIAG-006 is terminal-escape safety.
- **Totals:** 87 tests pass on GCC dev and release, Clang dev, and Clang ASan/UBSan. clang-tidy and format are clean. 11 mutations were all caught.
- **Bugs:** BUG-0006 (UBSan `vptr` vs `-fno-rtti` breaks ASan/UBSan links) and BUG-0007 (the `-->` line pointed at a secondary label).

## Acceptance criteria

- Golden tests for human output
- JSON output validates against the schema
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: JSON render parses back to equal diagnostics
- Law: output order independent of report order
