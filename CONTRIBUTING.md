---
title: Contributing
section: root
summary: How to pick up a ticket and get it merged.
---

# Contributing

## The workflow

1. **Pick a ticket.** Choose the lowest open wave and slice in [epics/](epics/README.md). Check that its dependencies are done.
2. **Write the manual first.** Update the man pages listed in the ticket and get them reviewed (ADR-0009).
3. **Write the laws.** Add the ticket's laws as RapidCheck properties or Keel proofs, plus regression tests. They should fail at first.
4. **Implement** inside one library where possible. Follow the [Engineering Standards](docs/06-engineering-standards.md).
5. **Make it green**: `ctest --preset dev`, and from W1, `keel prove` on examples and std. To reproduce any CI job locally, run `tools/ci/lane.sh build <preset> && tools/ci/lane.sh test <preset>`, plus `tools/ci/lane.sh format`.
6. **Update the living docs**: a DEVLOG entry (always), the Assurance Ledger, CHANGELOG, and BUGS if you fixed one.
7. **Open a PR** titled `KEEL-123: summary` and tick the Definition of Done checklist.

## Ground rules

- No unsound shortcuts. `unknown` is a failure. There is no skip-proofs flag (ADR-0008).
- Three lines beat ten (P3).
- TCB directories (`compiler/vc`, `compiler/logic`, `compiler/smt`, `compiler/cgen`, `rt`) need two reviewers.
- Every bug fix comes with a regression test, usually one `.kl`/`.ktest` file in `tests/regress/` (see ktest(1)), and an answer to "which law would have caught this?".
