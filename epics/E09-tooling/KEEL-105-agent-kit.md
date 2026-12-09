---
title: "KEEL-105: Agent kit"
section: tickets
summary: "`keel guide`, AGENTS.md template, documented agent loop; validated by an agent completing tickets."
---

# KEEL-105: Agent kit

| Field | Value |
|---|---|
| Epic | [E09 Developer Tooling](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.3 Assurance and agents |
| Story | US-09.3: as an AI agent, I want a guide and stable JSON output, so that I can write Keel and proofs autonomously |
| Depends on | [KEEL-055](../E05-backend/KEEL-055-keel-toml-keel-new-project-discovery.md), [KEEL-039](../E04-verification/KEEL-039-explain-timings-smt-out.md) |
| Status | Done |

## Summary

`keel guide`, AGENTS.md template, documented agent loop; validated by an agent completing tickets.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-agents(7)](../../manual/keel-agents.7.md)

## Subtasks

- [x] Write keel-agents(7)
- [x] `keel guide` prints it
- [x] AGENTS.md template in keel new
- [x] Trial: an agent completes 3 tickets; findings in DEVLOG
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Trial completed and documented
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-25. **The trial is completed and documented.** Three fresh agents, given only the keel binary and `keel guide`, each completed a ticket: an exact `clamp`, an `index_of_max` with loop invariants, and a bounded stack with a struct invariant and full contracts. Each first draft proved, and the results were checked independently. The DEVLOG lists their findings, all now in the guide.

- **Decided with the project lead:** fresh subagents for the trial; `keel guide` prints the page as Markdown; a compact page, all of it tested.
- **keel-agents(7):**
  - the loop and exit statuses, the rules and the commands;
  - the JSON fields, and the usual fix for each V code;
  - contracts, precisely;
  - a cheat-sheet program that the manual's tests prove, test and format-check.
- **`keel guide`** prints the page, embedded at configure time (AGENT-001).
- **AGENTS.md** is generated from the page's THE LOOP and RULES (`agents_md`), so the two agree by construction.
- **Fixed on the way:**
  - BUG-0057 (S1): wrapping operators in contracts did not wrap; ledger row VC-007;
  - BUG-0056: the Pages workflow could not build the site.
- **Not done here:** a way for an agent to ask which of its edits changed which obligations (`keel prove --explain` per function is the nearest).

