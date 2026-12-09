---
title: "KEEL-111: Port lexer to Keel"
section: tickets
summary: "keelc/lex.kl with differential testing against the C++ lexer."
---

# KEEL-111: Port lexer to Keel

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.1 Self-host the lexer |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-110](KEEL-110-self-hosting-gap-audit.md) |
| Status | Done |

## Summary

keelc/lex.kl with differential testing against the C++ lexer.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Port
- [x] Differential test over all .kl files in repo + fuzz corpus
- [x] Benchmark vs C++
- [x] A trusted budget for keelc/: `keel audit --max-trusted` in CI (KEEL-110: 0% for the lexer)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Identical token streams on corpus
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Diff: C++ and Keel lexers agree

## Outcome

Done 2026-11-28.

**The port.** `keelc/` holds all of keel_lex in 2,074 lines of Keel (docs/architecture/13-bootstrap.md section 7). `keel build` proves its 1,156 obligations, and keelc trusts none of its own lines (`selfhost/audit.ktest`, SELF-002).

**The differential.** `selfhost/lex-diff.ktest` gives identical dumps on all 2,235 corpus files, 14 edge inputs and 2,000 seeded random edits (SELF-001). The dumps cover tokens, flags, positions, comments, diagnostics and decoded literals. `selfhost/lex-diff-control.ktest` checks that the comparison isn't vacuous.

**The benchmark.** keelc-lex takes 0.43x the release C++ lexer's time on 1.76 million tokens. The bench lane gates it at 2x, and `bench/selfhost.json` records it (SELF-003).

**Bugs.** Building keelc found BUG-0066, and following it up found BUG-0068 (S1, a double drop). Both are fixed, with regress tests and a driver test that runs the must-pass ownership cases through the drop checker. BUG-0067 is open.

**Mutations.** 17 of 18 caught. K11 is equivalent: a decoded string never has a hex escape above 7F.

