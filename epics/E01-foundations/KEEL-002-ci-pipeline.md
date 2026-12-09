---
title: "KEEL-002: CI pipeline"
section: tickets
summary: "GitHub Actions (or equivalent) running build, unit, property, smoke, regress, format and site lanes on every PR."
---

# KEEL-002: CI pipeline

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.1 Buildable skeleton |
| Story | US-01.2: as a maintainer, I want CI to run every test lane on every PR, so that regressions never reach main |
| Depends on | [KEEL-001](KEEL-001-repository-skeleton-and-cmake-presets.md) |
| Status | **Done** (2026-11-17). One manual step remains: run `tools/ci/protect-main.sh <owner/repo>` after the first push |

## Summary

GitHub Actions (or equivalent) running build, unit, property, smoke, regress, format and site lanes on every PR.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Matrix: ubuntu gcc/clang, macOS clang (plus gcc release and clang asan-ubsan legs)
- [x] Lanes: build, unit+prop, ktest smoke/regress, clang-format --check, site build (all test labels run in one ctest call per build, see Testing Strategy §6.1)
- [x] ASan/UBSan lane
- [x] Cache Z3 and build dirs (pip cache + ccache. Build trees deliberately **not** cached, see ADR-0013)
- [x] Required checks configured on main (`tools/ci/protect-main.sh`, required check `ci-ok`. Must be run once by a repo admin)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Failing test cannot merge:** the `ci-ok` gate fails unless every job is `success`. This is verified locally by `ci_gate_blocks_unless_all_green` and by mutation M1 (a failing test turns the test lane red). It takes effect on GitHub once `protect-main.sh` has been run.
- **Under 10 minutes:** every job has `timeout-minutes` ≤ 10. Locally, each build+test lane takes under 5 s. The real wall time (runner start-up, `apt`, `brew`) is **not yet measured** and will be recorded in the DEVLOG after the first GitHub run.
- **Smoke `keel --version`:** deferred to KEEL-050, which creates the binary. Its smoke test joins `ctest -L smoke` and therefore runs in CI with no workflow change. **Done in KEEL-050:** `keel_cli_matches_manual` runs `keel --version` in the smoke lane.
- **Not run:** `actionlint`. Downloading it was blocked in the build environment. The structural guardrails CI-001 to CI-005 run instead as a permanent smoke test.
- **Decisions:** ADR-0013 (CI design). Resolves Q-10.
- **Bugs found and fixed:** BUG-0003 (FindZ3 lost the version of config-package installs; the macOS job would have failed on its first run).

## Acceptance criteria

- A PR with a failing test cannot merge
- Full CI under 10 minutes at W0
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Smoke: CI itself runs `keel --version`
