---
title: "KEEL-104: SARIF renderer"
section: tickets
summary: "SARIF 2.1.0 output for code-scanning UIs."
---

# KEEL-104: SARIF renderer

| Field | Value |
|---|---|
| Epic | [E09 Developer Tooling](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.3 Assurance and agents |
| Story | US-09.3: as an AI agent, I want a guide and stable JSON output, so that I can write Keel and proofs autonomously |
| Depends on | [KEEL-004](../E01-foundations/KEEL-004-diag-diagnostic-diagsink-human-and-json-renderer.md) |
| Status | Done |

## Summary

SARIF 2.1.0 output for code-scanning UIs.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-diagnostics(5)](../../manual/keel-diagnostics.5.md)

## Subtasks

- [x] SarifRenderer
- [x] Schema validation test
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Output validates against SARIF schema
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-25. **Output validates against the SARIF schema:** the OASIS SARIF 2.1.0 schema is vendored (`tests/smoke/diag/sarif-schema-2.1.0.json`), and keel's logs are validated against it on the diagnostics fixture, on random bytes, and in every driver test.

- **Decided with the project lead:** `--diag=sarif` for check, prove, build, fmt and doc, refused elsewhere; paths relative to `%SRCROOT%`; the schema vendored; everything in each result; links to https://keel-lang.vortixwave.com/.
- **SarifRenderer:**
  - `SarifLog` (batches, one document) and `SarifRenderer` (one batch) in `keel_diag`;
  - `SarifOptions::locate` from the driver, which records the package's root;
  - `errors_anchor` for each rule's helpUri, checked against keel-errors(7) rendered as the site renders it;
  - `KEEL_DOCS_URL` for the site's address.
- **Tests:**
  - three smoke tests: the schema on the fixture, the schema on random bytes, and the anchors of all 62 codes;
  - a reviewed golden of the fixture's log;
  - four driver ktests: commands, paths, fmt and doc, refusals;
  - unit tests;
  - laws SARIF-001 and SARIF-002.
- **Mutation testing:** 21 mutants, all caught.
- **Fixed on the way:** BUG-0055: `keel fmt --diag=json` printed a header and a summary per file. It now gathers its files into one stream (`JsonLog`, law DIAG-008).
- **Not done here:** the docs site is behind, so links to recent entries need it rebuilt and published. Also not done: `partialFingerprints`, and fixes (SARIF's `fixes`, from a diagnostic's help).

