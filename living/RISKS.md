---
title: Risk Register
section: living
summary: What could sink the project and what we are doing about it.
---

# Risk Register

Likelihood and impact are scored 1 (low) to 5 (high). Reviewed at every wave exit.

| ID | Risk | L | I | Mitigation | Owner | Status |
|---|---|---|---|---|---|---|
| R-01 | SMT proofs are unstable (pass, then time out after unrelated edits) | 4 | 4 | Modular verification, opaque spec fns, small contexts, `--stability`, pinned Z3 | Proof lead | Open |
| R-02 | Unsoundness in the VC generator | 3 | 5 | must_fail corpus, mutation testing, two-reviewer rule for TCB, long-term self-proof | Proof lead | Open |
| R-03 | Proof annotation burden too high for users | 3 | 4 | Auto `for` invariants, std lemma library, agent kit, `--explain` | Language lead | Open |
| R-04 | Second-class references too restrictive for real code | 3 | 3 | Patterns section in the manual. Revisit at W4 exit with real programs. ADR if relaxed | Language lead | Open |
| R-05 | C compiler miscompiles or exploits UB in generated C | 2 | 4 | UB-free codegen rules, differential gcc/clang, sanitizers | Codegen lead | Open |
| R-06 | Z3 bug yields a false `unsat` | 1 | 5 | cvc5 cross-check nightly | Proof lead | Open |
| R-07 | Scope creep delays self-hosting indefinitely | 4 | 3 | Wave exit gates. Features not in PRD go to OPEN_QUESTIONS first | Project lead | Open |
| R-08 | Docs drift from implementation | 3 | 3 | Manual-first, manual example extraction tests | Docs lead | Open |
| R-09 | Bit-level kernel code is slow to prove | 3 | 3 | `@bitvector` opt-in. Small trusted helpers | Systems lead | Open |
| R-11 | Z3 installation friction slows onboarding (distro versions too old, pip wheel non-standard) | 3 | 2 | ADR-0012: minimum version locally, strict pin in CI only. `FindZ3` supports config packages, Homebrew, apt and pip. Install table in standards §3a | Project lead | Mitigated |
| R-12 | The workflow has never run on GitHub: syntax, runner-image or macOS problems surface only on first push | 3 | 2 | Structural guardrails (CI-001 to CI-005), simulated Homebrew Z3 test, all lanes reproduced locally. Verify on first push and record in the DEVLOG | Project lead | Open |
| R-13 | First configure downloads doctest and RapidCheck from GitHub, so offline or air-gapped builds fail | 2 | 2 | Pinned commits. Offline: `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` with a populated `_deps`, or `-DFETCHCONTENT_SOURCE_DIR_RAPIDCHECK=<path>` (standards §3a). Vendor if this becomes a problem | Project lead | Accepted |
| R-10 | Concurrency verification proves too hard for W8 | 4 | 2 | Keep W8 open-ended. Ship W0–W7 value without it | Project lead | Open |
