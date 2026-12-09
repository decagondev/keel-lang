---
title: "ADR-0013: CI design: one lane script, one required check"
section: adr
summary: How CI is structured, what is cached, and how merges are gated.
---

# ADR-0013: CI design: one lane script, one required check

**Status:** Accepted · **Date:** 2026-11-17 · **Ticket:** KEEL-002 · **Resolves:** Q-10

## Context
CI must gate merges (a failing test cannot merge), stay under 10 minutes, and cover GCC, Clang, macOS and the sanitizers. Two failure modes are common in CI:
- **Drift:** logic hidden in workflow YAML means "works locally, fails in CI".
- **Brittle protection:** branch protection that lists every job by name silently stops protecting when a job is renamed.

## Decision
1. **All logic lives in `tools/ci/lane.sh`.** The workflow provisions a runner and calls `lane.sh <lane> [preset]`. Developers run the same command locally.
2. **One required check, `ci-ok`.** It `needs` every job and fails unless all of them succeeded, including the skipped and cancelled cases. Branch protection names only `ci-ok`, applied by `tools/ci/protect-main.sh`.
3. **Cache inputs and compiler outputs, not build directories.**
   - Cache: the pip download cache (pinned Z3 wheel) and a **ccache** directory keyed by job and source hash.
   - Don't cache CMake build trees. A restored build tree can mask configuration bugs and give false greens, while ccache gives most of the speed without that risk.
   - This is a deliberate deviation from the ticket's "cache build dirs" wording.
4. **Z3:** Linux jobs install the pinned pip wheel and configure with `KEEL_STRICT_Z3=ON` (ADR-0012). macOS uses Homebrew's newest Z3, non-strict, as the upgrade canary (resolves Q-10).
5. **First-party actions only** (`actions/checkout`, `actions/setup-python`, `actions/cache`), pinned to major versions, with `permissions: contents: read`. Third-party actions would join the supply chain of a project whose output is trust.
6. **Concurrency:** a newer push to the same PR cancels the older run.

## Consequences
- Good: CI is reproducible locally by construction, and protection survives refactors of the job list.
- Good: adding a lane is one function in `lane.sh` plus one job. `ci-ok` automatically requires it once it is added to `needs`.
- Cost: `lane.sh` is code and needs care. It is kept small, with `set -euo pipefail` and no clever logic.
- Cost: the macOS job can fail when Homebrew ships a Z3 that breaks the build. That is the purpose of a canary: it gets fixed or pinned in a PR.
