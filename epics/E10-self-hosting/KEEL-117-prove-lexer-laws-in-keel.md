---
title: "KEEL-117: Prove lexer laws in Keel"
section: tickets
summary: "Turn LEX-001/002 properties into proven Keel laws."
---

# KEEL-117: Prove lexer laws in Keel

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.4 Retire C++ |
| Story | US-10.3: as an user, I want laws proven about the compiler, so that the trusted base keeps shrinking |
| Depends on | [KEEL-111](KEEL-111-port-lexer-to-keel.md) |
| Status | Todo |

## Summary

Turn LEX-001/002 properties into proven Keel laws.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [ ] State laws in keelc/lex.kl
- [ ] Prove with lemmas
- [ ] Update ASSURANCE_LEDGER: property → proof
- [ ] Remove now-redundant unit tests
- [ ] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Ledger shows LEX laws as Proven
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
