---
title: Open Questions
section: living
summary: Design questions not yet decided. Each is closed by an ADR.
---

# Open Questions

| ID | Question | Needed by | Options | Leaning |
|---|---|---|---|---|
| Q-01 | Final language name | W6 (before public docs push) | Keel, others | Keel |
| Q-02 | Should `&` refs be allowed in struct fields with a restricted "view" type later? | W4 exit | Keep second-class / add views | Keep, revisit with data |
| Q-04 | Package manager and registry | W6 | none / git deps / registry | git deps only |
| Q-05 | Closures / function values | W4 | none / non-capturing fn pointers / capturing | non-capturing fn pointers |
| Q-06 | Unicode identifiers | W1 | ASCII only / XID | ASCII only (simplest for tools) |
| Q-07 | Integer literal default type | W1 | i32 / i64 / error when unconstrained | i32 (matches Rust) |
| Q-08 | `str` as distinct type or alias of `&[u8]` with UTF-8 invariant | W6 | distinct / refinement alias | refinement alias |
| Q-09 | LLVM backend: ever? | W7 | yes / no | decide after self-hosting |
| Q-11 | Should the checker take a literal's value and suffix from the lexer's token instead of re-parsing its text (BUG-0025)? | W2 exit | keep `parse_int` / token carries both | token carries both: one implementation of the rule |
| Q-12 | Should an unannotated literal array use its later context (`let xs = [1, 3]` then `find(&xs)` wanting `&[u32]`)? Today it is `[i32; n]` and needs `let xs: [u32; 2]` | W2 exit | local only (today) / infer from first use | local only: matches the literal rule, errors name the fix |
| Q-16 | A `match` join drops what an arm learned (an assert, a lemma's `ensures`); an `if` join keeps it under the branch's condition since KEEL-096. Should arms keep theirs under the arm's condition too? Found in KEEL-096 (std.spec's induction is an `if`) | W4 (with generic lemmas, when std.slice proves by induction over enums) | keep dropping (sound, weaker) / keep each arm's facts under its taken condition, as `if` does | the second: the same rule for both joins, and nothing an `if` can prove that a `match` cannot |
| Q-17 | The per-obligation timeout is wall-clock (2000 ms), so a result can depend on machine load: `odd_squares.kl`'s nonlinear V0002 query takes 230 ms alone and passed 2 s with ctest at `-j16` on 2 cores (found in KEEL-090). Should the timeout be a Z3 resource limit (`rlimit`), which is deterministic, with wall-clock only as a backstop? | W3 exit | wall-clock only / rlimit plus wall-clock backstop | rlimit plus backstop (determinism across machines and CI load) |
| Q-14 | Who builds `loop { }` and the divergence exemptions? keel-control(7) and keel-functions(7) describe `loop`, `-> never` loops and `@may_diverge`, but no ticket owns `loop` (it does not parse), `while true` is not typed `never`, and attributes are KEEL-083 (W5). Found in KEEL-036 | W5 (kernel main loops, KEEL-086) | add `loop` to KEEL-083's attribute work / a W2 front-end ticket now / drop `loop` for `while true` typed `never` | W5 with KEEL-083: until then termination is proven for every function, and nothing in W2 to W4 needs to diverge |
| Q-13 | How should rare law crashes be caught, and should there be a fuzz target for the whole front end (BUG-0024)? | W1 exit | a `lane.sh repro <law> <n>` loop that keeps the output of any crash; a `check` fuzz target running lex to HIR validation | both: the loop found BUG-0024 in 40 runs after two lost sightings |

## Resolved

| ID | Question | Resolution |
|---|---|---|
| Q-03 | Overflow semantics in `--paranoid` builds: trap or saturate? | **Trap** (KEEL-059): a failed check is a `panic` with its location, exit 101. Saturating would hide the gap the check exists to find. |
| Q-15 | Recursive spec fns in loop invariants: one-level inline expansion left `occ(i)` and `occ(i + 1)` unrelated. | **The second option** (KEEL-041): every call of a spec fn is a value of one uninterpreted function, and unfolds to an equation at its arguments, guarded by the callee's `requires`, with fuel bounding the depth. Call sites meet, so `count.kl`, `digits.kl` and `nested_loops.kl` now prove exact specs. Inside a quantifier a call still inlines one level. |
| Q-10 | Should CI add a non-strict lane on the newest Z3? | **Yes**: the macOS job uses Homebrew's newest Z3, non-strict ([ADR-0013](../docs/adr/0013-ci-design.md)). **Reopened by [ADR-0014](../docs/adr/0014-heavy-ci-on-demand.md):** the macOS job was dropped, so no lane tries the newest Z3 now. |
