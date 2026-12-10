---
title: "ADR-0014: Heavy CI lanes run on demand"
section: adr
summary: Pushes and PRs run only the quick checks; builds, tests, proofs and the site run when a person starts them.
---

# ADR-0014: Heavy CI lanes run on demand

## Status
Accepted. Supersedes the job list and the 10-minute budget of [ADR-0013](0013-ci-design.md). ADR-0013's single lane script and single required check stand.

## Context
- **The jobs no longer fit the budget.** ADR-0013 ran every build and test job on each push and PR, each within 10 minutes. The suite has outgrown that:
  - The self-hosted keelc build alone takes 13 to 17 minutes (KEEL-136), and over an hour under the sanitizers (KEEL-138).
  - Even the release build behind `proofs` and `site` does not finish in 10 minutes on a cold two-core runner.
- **Every run has failed.** Every CI run since the repository was imported has been cancelled at the limit. The macOS runner configuration (`macos-14`) is also no longer accepted.
- **The suite already runs locally.** The full suite runs before every push, in WSL. A CI run of it on every PR repeats that work for no new information.

## Decision
We will split CI by trigger:
- **On every push to `main` and every PR,** `.github/workflows/ci.yml` runs only the quick checks: `format` and `living`. The `ci-ok` gate still needs every job in that file.
- **The heavy jobs move to `.github/workflows/full.yml`.** These are the Linux build-and-test matrix (gcc dev, clang dev, gcc release, asan-ubsan), `proofs` (mutation testing) and `site`.
  - `full.yml` starts only by `workflow_dispatch`: "Run workflow" on the Actions tab, or `gh workflow run full --ref <branch>`.
  - Its jobs get time limits that fit the real work: 180 minutes for build-and-test, which covers the sanitizer leg, and 30 for `proofs` and `site`. CI-003 already allows up to 360 minutes in a workflow only a person can start.
- **The macOS job is dropped.** Nobody here runs macOS, and its runner image is no longer offered.

## Consequences
- Good: PR checks finish in about a minute, and `ci-ok` is green or red for real reasons, not because a job hit its time limit.
- Good: a full run is one click, and it can finish.
- Good: no guardrail changes.
  - `ci-ok` still needs every job in `ci.yml`, and still blocks failed, cancelled and skipped jobs (CI-001, CI-006).
  - `full.yml` is held to the 360-minute manual budget by CI-003. If anyone adds a push or PR trigger to it, CI-003 fails it against the 10-minute budget.
- Accepted cost: a green `ci-ok` no longer means CI built and tested the change. The local run before each push is that check. Start `full.yml` before a release, after toolchain changes, or whenever a second opinion is worth the runner time.
- Accepted cost: no lane tries the newest Z3 any more. Q-10's canary is gone until a lane takes it up again.
- Follow-up: `nightly.yml` still builds the compiler on a schedule within 25–30 minutes. It is left unchanged here.

## Alternatives considered
| Option | Why not |
|---|---|
| Raise the timeouts and keep every job on every PR | Hours of runner time on each PR to repeat the local run |
| A short PR lane (build plus `smoke`, `unit`, `regress`) | Still a full build on a cold runner, and still a repeat of the local run |
| Let `ci-ok` accept skipped heavy jobs | Weakens CI-006, and keeps jobs in `ci.yml` that never run there |
