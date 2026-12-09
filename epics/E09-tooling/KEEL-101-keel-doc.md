---
title: "KEEL-101: keel doc"
section: tickets
summary: "HTML API docs from doc comments and contracts, styled like the manual."
---

# KEEL-101: keel doc

| Field | Value |
|---|---|
| Epic | [E09 Developer Tooling](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.1 Editor experience |
| Story | US-09.1: as a Keel programmer, I want one canonical format, so that code reviews are about logic, not style |
| Depends on | [KEEL-090](../E08-stdlib/KEEL-090-std-core-std-option-std-result.md) |
| Status | Done |

## Summary

HTML API docs from doc comments and contracts, styled like the manual.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-doc(1)](../../manual/keel-doc.1.md)

## Subtasks

- [x] Manual first
- [x] Doc extraction
- [x] HTML templates reusing site CSS
- [x] Generate std docs into site
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- std API docs published with contracts
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-25. **std's API docs are published with contracts:** the site lane runs `keel doc --std -o site/api/std`, the site has an API tab, and the link checker covers the pages.

- **Decided with the project lead:** the site job builds keel; public items, with `--private` for all; a Markdown subset in comments; trusted, extern and compiler-written marks with the source line.
- **Doc extraction:** a new `doc` library on top of `fmt`. Declarations are printed by keel fmt from copies of the items without their bodies (a spec fn keeps its body). Marks come from syntax, by keel-audit(1)'s rule.
- **HTML templates reusing site CSS:** `tools/site/style.css` is embedded at configure time and written beside the pages, which use the site's shell.
- **Tests:** goldens as readable outlines (`tests/regress/doc/outline.py`) for every kind of item, `--private`, the Markdown subset (escaping and refused links included), a whole page, a package, `--std`, and every exit status.
- **Mutation testing:** 25 mutants, all caught.
- **Not done here:** cross-links from a type in a signature to its entry, and module-level documentation (Keel has no syntax for it).
