# AGENTS.md: instructions for AI agents working on this repository

- Work ticket by ticket from `epics/`. Respect wave and slice order and dependencies.
- **Manual first**: update `manual/` pages listed in the ticket before code.
- Write laws and regression tests before implementation. Never delete a regression or smoke test.
- C++20, no exceptions or RTTI in `compiler/`, and no new library dependency edges without updating `docs/architecture/00-overview.md`.
- Keep changes small (< 400 lines). One library per PR where possible.
- Always add a dated entry to `living/DEVLOG.md` with a **Learned** line.
- Never weaken a law, `ensures` or test to make CI pass without explicit human approval.
- Never add `trusted`, `assume` or `@may_diverge` in Keel code without a human-approved reason in the PR.
