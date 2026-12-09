---
title: keel-prove(1)
section: manual
man: "1"
summary: Prove every obligation in a package or file.
---

# keel-prove(1)

## NAME

keel-prove: prove every obligation in a package or file

**Available:** W1 (`-j`, the cache, `--explain`, `--timings` and `--smt-out` from W2; `--stability` and `--cross` from W6, KEEL-043)

## SYNOPSIS

```sh
keel prove [options] [path]
```

## DESCRIPTION

Runs keel-check(1), then generates and discharges all proof obligations with the SMT solver. A solver timeout or `unknown` is an error (V0011).

**The proof cache.** Proven obligations are remembered in `.keel/cache/proofs/`, in the current directory (or the `-C` directory), so a second run proves only what changed.

- **Key:** each entry is named by a hash of the obligation's query, normalized so that renaming variables does not change it, together with keel's version and the solver's name and version. Editing a function's body therefore re-proves only that function. Editing its contract re-proves its callers too, whose obligations include it. A new keel or Z3 version starts afresh: a cache is trusted only by the keel that wrote it.
- **Only proofs are cached.** A failure, a timeout or an unsupported construct is tried again on every run, so a stale error is never shown. The timeout is not part of the key: what was proven stays proven.
- **The directory** holds one empty file per proof. It is safe to delete, and safe to share between machines with the same solver version.
- `--no-cache` neither reads nor writes it.

A program with errors from keel-check(1) is not proved: those errors are reported and nothing more. Each obligation that fails is one diagnostic (keel-errors(7) `V` codes), pointing at what was not proven, with a counterexample when the solver found one. `keel prove` succeeds (exit `0`) only when every obligation of every function is proven.

**What it proves.**

- **W1:** straight-line code and `if`: `let`, `var`, assignment, `return`, blocks, calls (by their contracts), `spec fn` calls, lemmas, `assert`, and every machine operation's safety obligation.
- **W2:** loops (`while`, `for`, invariants, termination), arrays and slices (bounds, slicing, element writes) and quantifiers (keel-contracts(7) VERIFICATION).

What it cannot handle yet is reported, never skipped: `match` and struct fields (W3), `law`s and `test` blocks (W3), writing through a `&mut` parameter (W4) and indexing a `str` (W6) are each a V0011 that names the construct and its wave. The options marked below arrive with their waves.

**Scheduling.** Obligations are independent. `-j <n>` proves `n` at a time, each worker with its own solver, smallest first, so most results arrive quickly. The output does not depend on `-j` or on timing: diagnostics come in source order, and `--fail-fast` reports the first failing obligation *in source order* (every obligation before it proven, every one after it skipped), however the workers happened to finish.

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=human|json|sarif` | Diagnostic format (default human; json emits one object per line; sarif one SARIF 2.1.0 log). See keel-diagnostics(5) |
| `-q, --quiet` | Only print errors |
| `--color=auto|always|never` | Colour output |
| `--fail-fast` | Stop at the first failure, in source order (good for agents) |
| `--timeout <ms>` | Default per-obligation timeout, 2000 when not given (keel.toml: proof.timeout_ms) |
| `-j <n>`, `-j<n>` | Parallel solver workers, `n >= 1` (default: the number of cores; keel.toml: proof.jobs) |
| `--explain <fn>` | After proving, list every obligation of function `fn`: its code, place, status, goal, and what was known there (EXPLAIN below). Not with `--diag=sarif` |
| `--timings` | After proving, print the totals, the cache's share and the 10 slowest obligations on stderr (TIMINGS below) |
| `--smt-out <dir>` | Also write each obligation's query to `<dir>` as a standalone `.smt2` file that any SMT-LIB solver can replay (SMT OUTPUT below) |
| `--no-cache` | Do not read or write the proof cache |
| `--stability <n>` | Prove every obligation again under `n` more solver seeds, 1 to 64, without the cache: one whose verdict is not the same every time is W0100, a warning (STABILITY below) |
| `--cross <solver>` | Also prove every obligation with `<solver>`, `z3` or `cvc5`, and compare: a proof one solver refutes is an internal error (CROSS-CHECKING below) |

Every keel-check(1) option is accepted too. An option marked with a wave is refused until then (exit `2`, naming the wave).

## EXPLAIN

`--explain f` prints, on stdout after the usual output (the diagnostics, then `proved N obligations`), one block per obligation of `f`, in source order:

```text
fn sum_to: 9 obligations
1. V0005 sum.kl:9:5 proven
   goal:    i@1 == %t@1 || %t@1 <= i@1 && i@1 <= %t@2
   knowing: (nothing beyond the types)
2. V0005 sum.kl:10:19 proven
   goal:    total@1 == i@1 * (i@1 - 1) / 2
   knowing: i@1 == %t@1 || %t@1 <= i@1 && i@1 <= %t@2
...
```

(examples/sum.kl: the `for` loop's automatic invariant, then the user's, each on entry. `%t@1` and `%t@2` are the range's two ends, evaluated once.)

- **Status:** `proven`, `proven (cached)`, `failed` (a counterexample exists), `unknown` (the solver gave up), `not supported yet`, or `not tried` (after `--fail-fast` stopped).
- **The goal and what is known** are written in Keel syntax over the prover's variables: `x@2` is `x` after its second assignment, `%t@1` a value with no source name. `div` and `mod`, when they appear, are Euclidean (Keel's `/` and `%` print as themselves). "Knowing" lists what the path assumes there: `requires`, branch conditions, loop invariants, and what was proven before it. It leaves out definitions (that `i@1` is the value it was given) and the facts every value has (a `u8` is between 0 and 255).
- **An unsupported construct** has no goal: its `why:` line says what is missing and which wave brings it.
- A function with no obligations says so. A name that is not a function in the file is an error (exit `2`).

With `--diag=json`, each obligation is one JSON object per line instead, after the diagnostics stream: `{"function", "index", "code", "line", "column", "status", "goal", "knowing": [...]}`. The tests pin both forms: `tests/regress/prove/explain.ktest`.

## TIMINGS

`--timings` prints, on stderr:

```text
timings: 87 obligations, 255 ms of solving on 4 workers, 0 from the cache
  8 ms  V0008 arrays.kl:159:5 in per_i_values
  8 ms  V0002 arrays.kl:134:13 in all_small
  4 ms  V0006 arrays.kl:52:19 in search
  ...
```

The first line gives the total solving time, summed over the workers (`-j`, or keel.toml `proof.jobs`, or one per core), and the cache's share. Then come the 10 slowest obligations that were solved, slowest first. A cached obligation takes no time. Times vary from run to run; nothing else does.

## SMT OUTPUT

`--smt-out dir` writes one file per obligation that has a query (an unsupported construct has none): `dir/<n>-<function>-<code>.smt2`, numbered in source order. Each file is a self-contained SMT-LIB 2 script, the same one keel solves. It sets keel's timeout, asserts the assumptions and the negated goal, and ends with `(check-sat)`. So `z3 dir/0001-add-V0003.smt2` answers `unsat` for a proven obligation, `sat` for a failed one, and `unknown` (or `timeout`) where keel said V0011. Comment lines at the top say which obligation it is, and what keel concluded (`; keel: unsat (proven)`). `tests/smt-replay/` replays every file of the proof corpus with the `z3` binary and checks that it agrees. The directory is created if needed. Files from an earlier run are overwritten, not removed.

## STABILITY

A proof that holds under one solver seed and fails under another is **flaky**: a change anywhere, even a renamed variable, can break it. `--stability n` finds them.

After the usual proving (under seed 0), every obligation that has a query is proven again under seeds 1 to `n`, with the same timeout. An obligation whose verdict is not the same under every seed is reported as W0100, at its place:

```text
warning[W0100]: flaky proof
 --> src/main.kl:7:13
  |
7 |     ensures result * result <= n
  |             ^^^^^^^^^^^^^^^^^^^^ proven under 3 of 6 seeds
  = note: proven under seeds 0, 2, 5; not proven under 1 (unknown), 3 (timeout), 4 (timeout)
  = help: treat it as V0011: split the function, add `assert` steps or a lemma until it is stable
```

- **It is a warning:** the exit status is what the first run decided. The nightly lane fails on any W0100.
- **The cache is neither read nor written,** so every seed really runs, and a flaky proof is not remembered as a proof.
- **The time is `n + 1` times a run without the cache.**
- **Each seed is that solver's own:** Z3's `random_seed`, cvc5's `seed`.

## CROSS-CHECKING

The solver is keel's largest trusted component. `--cross cvc5` checks its answers with a second solver of a different design: every obligation that has a query is proven by both, and their verdicts are compared.

| keel's solver | the other | What keel does |
|---|---|---|
| proven | proven | nothing |
| refuted (a counterexample) | refuted | nothing: the diagnostic is the first solver's |
| proven | refuted, or the other way round | **internal compiler error,** exit 3: a solver is wrong, or keel's translation is |
| either | unknown or timeout | counted in the summary |

A disagreement prints both verdicts, the obligation's place and code, and its query in SMT-LIB, so it can be replayed:

```text
keel: internal compiler error: z3 and cvc5 disagree on V0003 at src/main.kl:4:5
z3: proven; cvc5: refuted, with a = 4294967295, b = 1
(set-logic ALL) ...
```

It is a bug to report: record it in living/BUGS_AND_MITIGATIONS.md. After proving, `keel prove --cross` prints one line on stderr:

```text
cross-checked 41 obligations with cvc5 1.3.1: 41 agree, 0 undecided by cvc5, 0 undecided by z3
```

The cache is not read with `--cross`, so both solvers see every obligation. Proofs are still written to it. The other solver can be `z3` too, when keel's is cvc5 (keel.toml(5) `proof.solver`).

cvc5 is optional: a keel built without it (`keel --version` does not name it) refuses `--cross cvc5` (exit 2), and reports `proof.solver = "cvc5"` as D0001. `--cross` naming keel's own solver is refused too (exit 2).

## EXAMPLES

```sh
keel prove src/add.kl
keel prove --diag=json --fail-fast src/add.kl
keel prove -j1 src/add.kl                    # one at a time: the same output, slower
keel prove --explain find src/search.kl
keel prove --timings --smt-out /tmp/q src/search.kl && z3 /tmp/q/0003-find-V0004.smt2
keel prove --stability 5 --cross cvc5            # what the nightly lane runs
```

## EXIT STATUS

`0` success · `1` errors in the source · `2` bad invocation or project · `3` internal compiler error · `4` C compiler failed on generated code (a Keel bug).

## SEE ALSO

[keel-proving(7)](keel-proving.7.md), [keel-errors(7)](keel-errors.7.md), [keel-diagnostics(5)](keel-diagnostics.5.md)
