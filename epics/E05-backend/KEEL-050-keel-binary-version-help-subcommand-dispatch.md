---
title: "KEEL-050: `keel` binary: --version, --help, subcommand dispatch"
section: tickets
summary: "The driver executable with git-style subcommand dispatch and stable exit codes; every subcommand except `--version`/`--help` initially prints `not yet"
---

# KEEL-050: `keel` binary: --version, --help, subcommand dispatch

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W0 Foundations |
| Slice | S0.1 Buildable skeleton |
| Story | US-05.3: as a CI engineer, I want stable exit codes and a project file, so that builds are scriptable |
| Depends on | [KEEL-001](../E01-foundations/KEEL-001-repository-skeleton-and-cmake-presets.md) |
| Status | Done |

## Summary

The driver executable with git-style subcommand dispatch and stable exit codes; every subcommand except `--version`/`--help` initially prints `not yet implemented` and exits 2.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel(1)](../../manual/keel.1.md)

## Subtasks

- [x] Write manual/keel.1.md first
- [x] Arg parser (hand-written, ~150 lines; no dependency)
- [x] Subcommand table
- [x] Exit codes per keel(1)
- [x] `keel check --dump-tokens` (keel-check(1)); then switch `tests/regress/lex/` from `%{lexdump}` to `%{keel} check --dump-tokens` and delete `tests/tools/lexdump.cpp` (KEEL-010); likewise `keel check --dump-ast` replaces `%{parsedump}` in `tests/regress/parse/` (KEEL-012)
- [x] Smoke test in tests/smoke/ (label `smoke`): this also closes KEEL-002's "CI runs `keel --version`" item, with no workflow change needed
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `keel --version` prints `keel 0.0.0 (z3 X.Y.Z)`
- Unknown subcommand exits 2 with a `did you mean`
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Smoke: version, help, unknown-command

## Outcome

- **Manual first:**
  - keel(1) gained `help`, options anywhere, the not-implemented and did-you-mean messages, and where invocation errors go
  - keel-check(1) gained `--stop-after`, `--dump-hir`, what is available now, and the dump rules
- **Arg parser:** hand-written, no dependency: global options anywhere, `--`, and each command judging its own options. Did-you-mean uses the keel-modules(7) rule.
- **Subcommand table:** keel(1)'s 12 commands with their waves. `keel_cli_matches_manual` checks the table against keel(1) and each page's **Available** line.
- **Exit codes per keel(1):**
  - 0 success; 1 source errors; 3 a validator failure
  - 2 for an invocation problem (stderr only) or a project problem (a D diagnostic)
- **`keel check`:** implemented as far as the compiler goes (lex, parse, resolve, types, HIR validation), with `--dump-tokens`, `--dump-ast`, `--dump-hir` and `--stop-after`. The lexer, parser and HIR goldens and the manual smoke scripts run `keel`. `tests/tools/lexdump.cpp` is deleted, and `parsedump` and `checkdump` lost their duplicate dumps.
- **Smoke:** version, help, unknown command and every unbuilt command (`keel_cli_matches_manual`). This closes KEEL-002's "CI runs `keel --version`".
- **Acceptance:**
  - `keel --version` prints `keel 0.0.0 (z3 4.13.4)` here
  - `keel chek` exits 2 with "did you mean `check`?"
- **Laws:** DRV-001 (exit codes and where an exit 2 is explained) and DRV-002 (suggestions). Both pass at 100k.
- **Mutations:** 20, all caught.
- **BUG-0024, open since KEEL-022, is fixed:** `forall (self): true` crashed `keel check`. Quantifier binders now refuse `self` (P0002). Its seed was caught by looping the law binary after it recurred in this ticket's clang run.
- **Not yet, each refused with exit 2 and its ticket or wave:**
  - projects (KEEL-055) and several files (KEEL-025)
  - SARIF (KEEL-104) and `--dump-kir` (the back end)
  - the pass pipeline and `--time-passes` (KEEL-051)

  An internal compiler error that is an assertion still aborts rather than exiting 3; that belongs to KEEL-051's error barrier.
