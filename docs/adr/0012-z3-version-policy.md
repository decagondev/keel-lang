---
title: "ADR-0012: Z3 version policy: minimum 4.13, CI pinned to 4.13.x"
section: adr
summary: How strictly the build pins the Z3 version, and why.
---

# ADR-0012: Z3 version policy: minimum 4.13, CI pinned to 4.13.x

**Status:** Accepted · **Date:** 2026-11-17 · **Ticket:** KEEL-001 · **Refines:** ADR-0002

## Context
ADR-0002 says Z3 is "pinned". While implementing KEEL-001 we found that a hard pin hurts onboarding badly:
- Ubuntu 24.04's `libz3-dev` is 4.8.12, which is too old.
- Homebrew tracks the newest release.
- The pip `z3-solver` wheel ships headers and a shared library, but no `z3_version.h` and no CMake package.

At the same time, proof stability (RISK R-01) and the proof cache require that *verdicts* come from one known solver version.

## Decision
- **Configure requires Z3 ≥ 4.13.0.** Older versions fail with install instructions.
- **CI pins 4.13.x** by configuring with `-DKEEL_STRICT_Z3=ON`, which turns a version mismatch into an error.
- **Locally**, a different version gives a configure **warning**, not an error.
- The version is detected by **running** `Z3_get_version()` at configure time, which works for every install method, not just one with a version header.
- The proof cache key already includes the solver version (architecture/08 §3), so mixed versions can never share cached verdicts.

## Consequences
- Good: any developer can build with whatever Z3 ≥ 4.13 they have. CI remains the single source of truth for verdicts.
- Cost: a proof might pass locally on a newer Z3 and fail in CI. This is accepted. CI is authoritative, and the warning says so.
- Follow-up: KEEL-002 sets `KEEL_STRICT_Z3=ON` in CI. Upgrading the pin is a deliberate PR with a `--stability` run (from W6).
