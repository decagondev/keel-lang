---
title: "KEEL-008: Living documents and Definition of Done"
section: tickets
summary: "Adopt living/ documents, PR template with DoD checklist, and the devlog habit."
---

# KEEL-008: Living documents and Definition of Done

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.4 Docs and process |
| Story | US-01.2: as a maintainer, I want CI to run every test lane on every PR, so that regressions never reach main |
| Depends on | [KEEL-002](KEEL-002-ci-pipeline.md) |
| Status | **Done** (2026-11-17) |

## Summary

Adopt living/ documents, PR template with DoD checklist, and the devlog habit.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] PR template with DoD checklist
- [x] CODEOWNERS for manual/ and TCB dirs
- [x] First DEVLOG entry
- [x] Seed RISKS and OPEN_QUESTIONS
- [x] Check script: PRs touching compiler/ must touch living/DEVLOG.md (`tools/ci/check_living_docs.py`, CI job `living`)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **DoD checklist on every PR:** `.github/pull_request_template.md` (since the design baseline, extended in KEEL-001, 003, 005 and 006).
- **CI warns when DEVLOG is not updated, and goes further.** Code changes (`compiler/`, `std/`, `rt/`, `tools/`, `cmake/`) without an entry **fail**. Doc-only changes **warn**. An entry must add a dated heading and a `**Learned:**` line, and old entries do not count. Errors appear as GitHub annotations on the PR. See docs/05 "What CI enforces".
- **Already in place from the baseline:** CODEOWNERS, the first DEVLOG entry, and seeded RISKS and OPEN_QUESTIONS.
- **Tests:** 8 ktest scenarios, each building a throwaway git repo with a base and a PR branch. 5 mutations were all caught. The lane was run end to end against a scenario repo, both failing and passing.

## Acceptance criteria

- DoD checklist appears on every PR
- CI warns when DEVLOG not updated
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added
