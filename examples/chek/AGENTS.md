# AGENTS.md: rules for AI agents working on `chek`

This package is written in Keel, whose compiler proves that every function meets its contract. Run `keel guide` for the whole guide (keel-agents(7)): the commands, how to read keel's JSON, how to fix each proof failure, and a syntax cheat sheet.

## The loop

```text
1. Read the laws, contracts and tests that apply: they are the requirements.
2. Edit the code. Keep each function small.
3. keel check --diag=json        fast: syntax, names, types, ownership
4. keel prove --diag=json --fail-fast
5. exit 0        -> keel test, keel fmt, then commit
   a V code      -> read its counterexample and help; fix the code, or give the prover a fact
   V0011         -> the solver gave up: split the function, add assert steps, or a lemma
6. Repeat from 2.
```

Exit statuses: `0` success, `1` errors in the source, `2` a bad command line or keel.toml, `3` a compiler bug (report it; do not work around it).

## Rules

- **Never weaken or delete a `law`, `ensures`, `invariant` or test to make a proof pass,** unless a human asked for that change. They are the human's requirements.
- **Never add `trusted`, `assume` or `extern`** without a human-approved reason recorded in the change. `keel audit` lists all of them; it should list nothing new after your change.
- **Prefer facts to rewrites.** Add a loop invariant, an `assert` step or a lemma before restructuring working code.
- **Keep functions small.** One failing obligation in a small function is easy to find and fix.
- **Run `keel fmt` before committing,** so diffs stay small.
