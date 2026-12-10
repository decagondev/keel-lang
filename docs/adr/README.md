---
title: Architecture Decision Records
section: adr
summary: Index of every significant decision and why it was made.
---

# Architecture Decision Records

One file per decision. ADRs are never edited after acceptance. A new ADR supersedes an old one. Use [the template](0000-template.md).

| ADR | Decision | Status |
|---|---|---|
| [0001](0001-cpp20-stage0.md) | C++20 for the stage-0 compiler | Accepted |
| [0002](0002-z3-behind-isolver.md) | Z3 first, behind an ISolver interface | Accepted |
| [0003](0003-emit-c11-first.md) | Emit C11 as the first backend | Accepted |
| [0004](0004-second-class-references.md) | Ownership with second-class references | Accepted |
| [0005](0005-proofs-as-primary-tests.md) | Proofs as the primary test; smoke and regression tests forever | Accepted |
| [0006](0006-int-encoding.md) | Integers encoded as SMT Int; bit-vectors opt-in | Accepted |
| [0007](0007-braces-and-newlines.md) | Braces for blocks, newlines end statements | Accepted |
| [0008](0008-unknown-is-failure.md) | Solver unknown is a failure; no unproven builds | Accepted |
| [0009](0009-manual-first.md) | Manual-first development | Accepted |
| [0010](0010-no-exceptions-no-rtti.md) | No exceptions or RTTI in the compiler core | Accepted |
| [0011](0011-math-arithmetic-in-specs.md) | Arithmetic in specs is mathematical | Accepted |
| [0012](0012-z3-version-policy.md) | Z3 version policy: minimum 4.13, CI pinned to 4.13.x | Accepted |
| [0013](0013-ci-design.md) | CI design: one lane script, one required check | Accepted; job list and budget superseded by 0014 |
| [0014](0014-heavy-ci-on-demand.md) | Heavy CI lanes run on demand; PRs run only the quick checks | Accepted |
