---
title: "KEEL-112: Port parser to Keel"
section: tickets
summary: "keelc/parse.kl with AST-dump differential testing."
---

# KEEL-112: Port parser to Keel

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-111](KEEL-111-port-lexer-to-keel.md) |
| Status | Done |

## Summary

keelc/parse.kl with AST-dump differential testing.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Port
- [x] AST dump format shared
- [x] Differential test
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Identical AST dumps on corpus
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-28.

**The port.** `keelc/src/{ast,parse,dump}.kl` hold the parser in about 3,800 lines (docs/architecture/13-bootstrap.md section 8). `keelc parse FILE…` prints the tree and every diagnostic. keelc proves 1,564 obligations, termination included, and trusts none of its 5,359 code lines.

**The dump format, shared.** `keel check --dump-ast` (ast::dump) is the format. It gained `type-args`, a call's type arguments, so that both sides show them. `tests/tools/frontdump.cpp` prints the C++ side, with the diagnostics in lexdump's form.

**The differential.** `selfhost/parse-diff.ktest` gives identical output on 2,236 files, 20 edge inputs and 2,000 seeded edits (SELF-004). `selfhost/lex-diff-control.ktest` checks that the comparison isn't vacuous at either stage.

**Speed.** keelc parse runs at 0.78x the C++ front end's time, gated at 2x (SELF-005).

**Bugs.** BUG-0071 (S1, fixed): deep types, type arguments, patterns, and impl or trait bodies overflowed the C++ parser's stack.

**Mutations.** 17 of 18 caught: K1 to K14 in keelc's parser, and B1, B2 and B4 in the C++ nesting checks. B3 is equivalent: an impl's header type is checked at the same depth before its body.
