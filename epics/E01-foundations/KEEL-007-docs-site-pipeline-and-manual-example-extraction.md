---
title: "KEEL-007: Docs site pipeline and manual example extraction"
section: tickets
summary: "CI builds site/ with tools/site/build.py and extracts every ```keel block marked `run` or `check` from manual/ into tests/manual/ so manual examples a"
---

# KEEL-007: Docs site pipeline and manual example extraction

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.4 Docs and process |
| Story | US-01.4: as an adopter, I want a docs site built from the same markdown as the repo, so that the docs are always current |
| Depends on | [KEEL-002](KEEL-002-ci-pipeline.md) |
| Status | **Done** (2026-11-17). One manual step: enable Pages (Settings → Pages → Source: GitHub Actions) |

## Summary

CI builds site/ with tools/site/build.py and extracts every ```keel block marked `run` or `check` from manual/ into tests/manual/ so manual examples are tested.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] CI step: python3 tools/site/build.py
- [x] Link checker over site/
- [x] Extractor: ```keel blocks → `<page>-<n>.kl` (generated in the build tree, not committed)
- [x] Blocks tagged `fail:V0003` expect that diagnostic (tag is an invisible `<!-- test: … -->` comment above the fence)
- [x] Publish site on main (Pages)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Broken internal link fails CI:** the `site` lane runs `tools/site/check_links.py` (SITE-001). Planting a missing page and a missing anchor in `docs/README.md` made the lane exit 1, naming both.
- **Manual examples run under `ctest -L manual` once W1 lands.** Tags are `<!-- test: check|run|fail:CODE W<n> -->` directly above a fence, invisible on GitHub and on the site. The extractor writes ktest files for waves ≤ `KEEL_IMPLEMENTED_WAVE` (0 today). If the wave is raised before `keel` exists, configure stops with a pointer to KEEL-050 (verified). **10 real examples are tagged** (W1: 5, W2: 2, W3: 2, W4: 1). `fail:` codes are checked against keel-errors(7).
- **Publish on main:** `.github/workflows/pages.yml`. The CI guardrails now cover every workflow: job-level `pages: write` / `id-token: write` only, and first-party actions only. Three mutations were caught.
- **Tests:** 8 new ktest files (site and manual). 7 mutations of the two tools were all caught. Totals: 107 tests pass.

## Acceptance criteria

- Broken internal link fails CI
- Manual examples run as part of `ctest -L manual` once W1 lands
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: every manual example parses (from W1)
