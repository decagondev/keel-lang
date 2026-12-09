---
title: "KEEL-055: keel.toml, keel new, project discovery"
section: tickets
summary: "Project files, package skeleton generation and discovery from the current directory."
---

# KEEL-055: keel.toml, keel new, project discovery

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.5 Projects |
| Story | US-05.3: as a CI engineer, I want stable exit codes and a project file, so that builds are scriptable |
| Depends on | [KEEL-054](KEEL-054-cc-invocation-hosted-rt-shim-keel-build-run.md) |
| Status | Done |

## Summary

Project files, package skeleton generation and discovery from the current directory.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel.toml(5)](../../manual/keel.toml.5.md)
- [keel-new(1)](../../manual/keel-new.1.md)

## Subtasks

- [x] Manual first: keel.toml(5), keel-new(1)
- [x] Minimal TOML parser for the documented subset
- [x] Unknown keys are D0002
- [x] `keel new` writes keel.toml, src/main.kl, AGENTS.md, .gitignore
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `keel new demo && cd demo && keel run` prints hello
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Manual first:** keel.toml(5) (SYNTAX, KEYS, FINDING THE PACKAGE, DIAGNOSTICS) and keel-new(1), with keel(1), keel-check(1), keel-build(1), keel-run(1), keel-prove(1) and keel-errors(7) D0001 to D0003 brought in line. Architecture: [10 §8](../../docs/architecture/10-driver.md).
- **The TOML parser** (`compiler/driver/src/manifest.cpp`) reads the documented subset. Arrays, literal and multi-line strings, floats, dates, dotted keys and nested inline tables are each named when found.
- **Unknown keys and tables are D0002**, with a did-you-mean (edit distance, or a unique key the word begins).
- **`keel new`** writes keel.toml, `src/main.kl` (or `src/lib.kl`), AGENTS.md and .gitignore. The acceptance holds: `keel new demo && cd demo && keel run` prints `hello, demo` (`regress/package/new-and-run.ktest`).
- **Discovery:** the nearest keel.toml up, or a directory given. Output and cache go under the package root, keel.toml settings apply, and the command line wins.
- **Laws:** TOML-001 and TOML-002 (Property, 300k cases each before merge), NEW-001 and PKG-001 (Tested). BUG-0030 was found by TOML-001 before merge.
- **Mutations:** P1 to P30, all caught.
- **Still a package is one file** until KEEL-025. Freestanding targets wait for W5 (KEEL-084), cvc5 for W6 (KEEL-043), and dependencies for Q-04.
