---
title: Living Documents
section: design
summary: The documents updated continuously during design and build, the rules for each, and the Definition of Done.
---

# Living Documents

Living documents are updated **in the same pull request** as the change they describe. A PR that changes the compiler without a DEVLOG entry is incomplete.

| Document | Purpose | Updated when | Format |
|---|---|---|---|
| [`living/DEVLOG.md`](../living/DEVLOG.md) | Narrative history of design and development: what, why and what we learned | **Every** PR touching `compiler/`, `std/`, `manual/` or `docs/` | Newest first, dated entries |
| [`living/BUGS_AND_MITIGATIONS.md`](../living/BUGS_AND_MITIGATIONS.md) | Every non-trivial bug: symptom, root cause, fix, mitigation, law | When a bug is found, then when it is fixed | One section per bug, `BUG-NNNN` |
| [`living/ASSURANCE_LEDGER.md`](../living/ASSURANCE_LEDGER.md) | Every law and its enforcement level | When a law is added or upgraded | Table |
| [`living/RISKS.md`](../living/RISKS.md) | Risk register: likelihood, impact, mitigation, owner | At wave boundaries, or when a risk changes | Table |
| [`living/OPEN_QUESTIONS.md`](../living/OPEN_QUESTIONS.md) | Undecided design questions | When raised. Closed by an ADR | List |
| [`living/CHANGELOG.md`](../living/CHANGELOG.md) | User-visible changes per release | Every user-visible PR | Keep a Changelog |
| [`living/GLOSSARY.md`](../living/GLOSSARY.md) | Shared vocabulary | When a new term appears in docs | Alphabetical |
| [`docs/adr/`](adr/README.md) | Decisions | When a significant decision is made | One file per decision |

## DEVLOG entry format

```markdown
## 2026-11-20: KEEL-010 lexer core
**Wave/slice:** W1 / S1.1 · **Author:** @name · **PR:** #12

**What:** Hand-written lexer for all W1 tokens. Newline flag added.
**Why this way:** Kept `nl_before` on tokens instead of synthesizing semicolons (see architecture/02 §1).
**Learned:** Doc comments need their own token kind or `keel doc` loses them.
**Laws:** LEX-001, LEX-002 now at `Property`.
**Next:** KEEL-011 continuation rule.
```

Short is fine. **"Learned" is the most valuable line.** Never skip it.

## BUGS_AND_MITIGATIONS entry format

```markdown
### BUG-0007: Overflow not detected in compound assignment
- **Found:** 2026-12-03 by mutation testing · **Severity:** Soundness (S0)
- **Symptom:** `x += 1` with `x: u8 = 255` verified.
- **Root cause:** Desugaring of `+=` happened after `defined(e)` collection.
- **Fix:** PR #41, desugar in HIR lowering before VC generation.
- **Regression test:** tests/proofs/must_fail/compound_overflow.kl
- **Law that would have caught it:** VC-007 "every machine arithmetic node yields an overflow obligation" (added at Property level).
- **Mitigation for the class:** HIR validator now rejects compound assignment nodes after lowering.
```

Severity scale: **S0 soundness** (the prover accepted something false; stop the line), S1 crash or wrong code, S2 wrong diagnostic, S3 cosmetic.

## Definition of Done

A ticket is done when:

- [ ] The man page(s) in the ticket are written or updated **and were reviewed before the code**.
- [ ] Laws listed in the ticket exist as tests or proofs, and the ledger is updated.
- [ ] Regression tests cover every new diagnostic and behaviour.
- [ ] New guardrail tests (tests that check a rule rather than a feature) were **mutation-tested once**: break the rule on purpose and watch the test fail (BUG-0002).
- [ ] `ctest` passes on all lanes. `keel prove` passes on examples and std.
- [ ] The code respects module boundaries. No new dependency edges without an architecture doc update.
- [ ] Living docs are updated: DEVLOG (always), CHANGELOG (if user-visible), BUGS (if a bug was fixed), RISKS/OPEN_QUESTIONS (if affected).
- [ ] The docs site builds with no broken links.
- [ ] Every command you wrote into a doc or README was **run**, and it worked (BUG-0009).
- [ ] The ticket's subtasks are all ticked, and its status is set to Done.

## What CI enforces

The living-docs check (`tools/ci/check_living_docs.py`, CI job `living`, law LIVING-001) compares a PR with its base branch:

| The PR changes… | Then… | If not |
|---|---|---|
| `compiler/`, `std/`, `rt/`, `tools/` or `cmake/` | `living/DEVLOG.md` gains an entry with a dated heading (`## YYYY-MM-DD: …`) and a `**Learned:**` line | **CI fails** |
| `manual/` or `docs/` only | the same entry is expected | CI **warns** (a typo fix needs no devlog entry) |
| anything else (tests, living docs, CI) | nothing is required | — |

The other rules are enforced by their own checks: the Assurance Ledger by `ledger_is_consistent` (LEDGER-001 to 006), links by the site lane (SITE-001), and manual example tags by MANUAL-001. CHANGELOG, BUGS and RISKS updates still need a human judgement, so they stay on the PR checklist.

## Rhythm

| Cadence | Ritual | Output |
|---|---|---|
| Every PR | DoD checklist | Living docs current |
| Weekly | 20-minute review of the DEVLOG and open bugs | Priorities adjusted |
| Wave exit | Review the exit gate, metrics, risks and ledger | DEVLOG "Wave N retrospective" entry, CHANGELOG release, tag |
