---
title: Testing Strategy
section: design
summary: How Keel moves from example tests to laws and proofs as the main testing construct, while keeping smoke and regression tests forever.
---

# Testing Strategy

> **Write the law first. Enforce it with the strongest tool available today. Upgrade the tool when a stronger one arrives. Never delete a regression test.**

## 1. Test kinds

| Kind | What it checks | Tool | Lives in | Runs |
|---|---|---|---|---|
| **Smoke** | The toolchain works end to end: `--version`, hello world, `keel new` then `run` | ktest | `tests/smoke/` | every PR, under 30 s |
| **Regression** | One test per fixed bug and per diagnostic code. Golden output | ktest | `tests/regress/` | every PR |
| **Unit** | Small C++ functions with examples | doctest | `tests/unit/` | every PR (pruned over time) |
| **Property (law)** | A law over many generated inputs | RapidCheck | `tests/prop/` | every PR |
| **Fuzz** | Crashes and law violations on arbitrary input (§8) | libFuzzer; replay of corpus and regressions in every build | `tests/fuzz/` | nightly (fuzzing), every PR (replay) |
| **Proof: must_pass** | Correct programs verify | `keel prove` | `tests/proofs/must_pass/` | every PR (from W1) |
| **Proof: must_fail** | Buggy programs are rejected with the right V-code | `keel prove` | `tests/proofs/must_fail/` | every PR (from W1) |
| **Mutation** | Specs and the VC generator are strong enough to catch mutants | `tools/mutate/keel_mutate.py` | `tests/proofs/mutation/` | every PR (from W2; about a minute) |
| **Differential codegen** | Generated C gives the same output at every opt level, with gcc and clang, and under UBSan/ASan | ktest | `tests/regress/run/` | every PR (from W2) |
| **Bounded model checking** | The C runtime `rt/` is correct | CBMC | `rt/proofs/` | every PR (from W5) |
| **Manual examples** | Every tagged example in the manual behaves as documented (§7) | extractor + ktest | build tree (generated) | every PR, from W1 |
| **Stability** | No flaky proofs | `--stability 5` | whole repo | nightly (from W6) |
| **Bootstrap** | stage2 == stage3 | CI job | — | every PR (from W7) |

## 2. The shift from tests to proofs

```mermaid
flowchart LR
    subgraph W0_W1["W0 to W1"]
        a1["Smoke + regress"]
        a2["Unit tests (many)"]
        a3["Laws as RapidCheck properties"]
    end
    subgraph W2_W6["W2 to W6"]
        b1["Smoke + regress"]
        b2["Unit tests (fewer)"]
        b3["Laws as properties for the C++ compiler"]
        b4["Laws as Keel proofs for std, examples, kernel"]
        b5["CBMC for rt/"]
    end
    subgraph W7_plus["W7 onwards"]
        c1["Smoke + regress (never deleted)"]
        c2["Laws as Keel proofs for the compiler itself"]
        c3["Few unit tests: only where proofs cannot reach"]
    end
    W0_W1 --> W2_W6 --> W7_plus
```

### 2.1 The Assurance Ledger

`living/ASSURANCE_LEDGER.md` lists every law with its current enforcement level:

| Level | Meaning |
|---|---|
| `Stated` | Written in the docs, not yet enforced (allowed only during design) |
| `Tested` | Example tests only |
| `Property` | RapidCheck property, 10k+ cases |
| `Bounded` | CBMC or bounded proof |
| `Proven` | Keel proof, all inputs |

A law only moves upward. A PR that lowers a law's level needs an ADR.

**The ledger is checked, not trusted** (KEEL-006). `tests/smoke/ledger/check_ledger.py` runs as the smoke test `ledger_is_consistent` and enforces these laws:

| ID | Law |
|---|---|
| LEDGER-001 | Every ID is unique and has the form `AREA-NNN` |
| LEDGER-002 | Every level is one of the five above |
| LEDGER-003 | Every `LAW("ID", ...)` in `tests/prop/` has a ledger row at level `Property` or higher |
| LEDGER-004 | Every row at level `Property` has at least one `LAW` in `tests/prop/`. The ledger cannot claim what no test checks |
| LEDGER-005 | Every test named in backticks in *Enforced by* exists in ctest. Renaming a test without updating the ledger fails |
| LEDGER-006 | A row is `Stated` exactly when its *Enforced by* is `—` |

**Row format** (one table, six columns): `| ID | Law | Component | Level | Enforced by | Target |`. In *Enforced by*, put **ctest names in backticks**. Write a doctest or RapidCheck case as `<lib>/<case name>` or just `<case name>`, and use `*` for a family (`core_no_exceptions_rtti_*`). Plain words, such as "mutation M5" or "nightly", are free text and are not checked.

### 2.2 When an example test may be deleted

A unit test can be removed when **all** of these hold:

1. A law at level `Proven` or `Property` covers the same behaviour.
2. The test is not a regression test for a recorded bug.
3. The ledger row links the law that replaces it.

Smoke and regression tests are **never** deleted. Proofs cannot see the things those tests guard against: a wrong spec, `trusted` code, the C compiler, the solver, the build system.

## 3. Proofs as early as possible

| When | What gets proved | How |
|---|---|---|
| **W0** | Compiler component laws | RapidCheck properties (`LAW("LEX-001", ...)`), ready to become Keel laws later |
| **W1** | Every example program, from the first slice that produces a binary | Keel + Z3. `must_pass`/`must_fail` corpora exist from the first proof |
| **W3** | std.core, option, result: 100% proven | Keel |
| **W5** | `rt/` C runtime | CBMC |
| **W7** | Compiler laws, starting with the lexer | Keel, self-hosted |

## 4. Directive format (ktest)

```keel
// RUN: keel prove %s --diag=json
// EXPECT-CODE: V0003 @ 4:5
// EXPECT-EXIT: 1
fn bad(a: u32, b: u32) -> u32 {
    a + b
}
```

```keel
// RUN: keel run %s
// EXPECT-OUT: 55
use std.io
fn main() { io.println_u64(sum_to(10)) }
```

The full semantics (directives, `%s`/`%S`/`%t`/`%{name}` substitutions, `--update`, exit codes) are specified in **[ktest(1)](../manual/ktest.1.md)**. In short:
- `RUN`, `EXPECT-EXIT`, `EXPECT-OUT` / `EXPECT-OUT-FILE` (golden files), `EXPECT-CODE: <code> [@ line:col]` (exact match against `--diag=json` output), and `XFAIL: <ticket + reason>` (an unexpected pass fails).
- Every file under `tests/regress/` and `tests/smoke/` is one ctest test, labelled `regress` or `smoke`.
- `--update` rewrites golden output. It must be used deliberately, and the new golden must be **read** before committing (BUG-0007).

## 5. Bug-driven testing

Every bug in `living/BUGS_AND_MITIGATIONS.md` must end with:

1. a regression test that failed before the fix, and
2. the answer to "which law would have caught this?". Either a new law is added to the ledger, or the reason none fits is recorded.

## 6. CI lanes

**Every CI step is one call to `tools/ci/lane.sh`.** The workflow only provisions machines, so any lane can be reproduced locally with the same command (ADR-0013).

### 6.1 Pull-request and on-demand jobs (KEEL-002, ADR-0014)

CI is split by trigger ([ADR-0014](adr/0014-heavy-ci-on-demand.md)). Pushes and PRs run only the quick checks. The full suite already runs locally before every push, so the heavy jobs run when a person starts them.

```mermaid
flowchart LR
    pr["push / pull request"] --> fmt["format"]
    pr --> liv["living"]
    fmt --> ok{"ci-ok"}
    liv --> ok
    ok --> merge["merge allowed"]
    hand["Run workflow (by hand)"] --> gcc["linux-gcc: dev"]
    hand --> clang["linux-clang: dev"]
    hand --> rel["linux-gcc: release"]
    hand --> asan["linux-clang: asan-ubsan"]
    hand --> mut["proofs: mutation testing"]
    hand --> site["site"]
```

**`ci.yml`: every push to `main` and every PR**

| Job | Runner | Lanes | Time limit |
|---|---|---|---|
| format | ubuntu-24.04 | `clang-format --dry-run --Werror` on C++ sources | 5 min |
| living | ubuntu-24.04 | DEVLOG entry present for code and doc changes (LIVING-001) | 3 min |
| **ci-ok** | ubuntu-24.04 | fails unless every job above succeeded | 2 min |

**`full.yml`: started by hand only** (`workflow_dispatch`: "Run workflow" on the Actions tab, or `gh workflow run full --ref <branch>`)

| Job | Runner | Lanes | Z3 | Time limit |
|---|---|---|---|---|
| linux-gcc-dev | ubuntu-24.04 | build + test + codegen + boot, `dev` | pip 4.13.4, **strict** | 180 min |
| linux-clang-dev | ubuntu-24.04 | the same, `dev` with `CXX=clang++` | pip 4.13.4, strict | 180 min |
| linux-gcc-release | ubuntu-24.04 | the same, `release` | pip 4.13.4, strict | 180 min |
| linux-asan-ubsan | ubuntu-24.04 | the same, `asan-ubsan` | pip 4.13.4, strict | 180 min |
| proofs | ubuntu-24.04 | `release` build, then mutation testing (§6.4) | pip 4.13.4, strict | 30 min |
| site | ubuntu-24.04 | `release` build, then `tools/site/build.py` | pip 4.13.4, strict | 30 min |

- **`ci-ok` is the only required status check.** It needs every job in `ci.yml`, and a failed, cancelled or skipped job blocks the merge (CI-001, CI-006). Adding or renaming jobs never needs a branch-protection change.
- **A green `ci-ok` does not mean CI built and tested the change.** The local run before each push is that check (§6.3). Start `full.yml` before a release, after toolchain changes, or whenever a second opinion is worth the runner time.
- **`full.yml` must stay manual-only.** CI-003 allows it up to 360 minutes only while `workflow_dispatch` is its sole trigger. A push or PR trigger would hold its jobs to the 10-minute budget, and they would fail it.
- **One ctest invocation per build.** Unit, property, smoke and regression tests run together, selected by label locally (`ctest -L smoke`). Separate jobs per label would rebuild the same tree four times.
- **No newest-Z3 canary.** The macOS job that was the canary (Q-10) is gone: nobody runs macOS here, and its runner image is no longer offered (ADR-0014).

### 6.2 Target topology (all waves)

```mermaid
flowchart TD
    pr["Pull request"] --> build["build (gcc, clang, macOS)"]
    build --> unit["unit + prop"]
    build --> smoke["smoke"]
    build --> regress["regress + manual examples"]
    build --> proofs["proofs: must_pass / must_fail"]
    pr --> mut["proofs lane: mutation testing (release build)"]
    build --> codegen["codegen: differential + sanitizers"]
    pr --> fmtc["format + lint"]
    pr --> site["site build + link check"]
    nightly["Nightly"] --> fuzz["fuzz (10 min per target, crashes filed)"]
    nightly --> stab["stability --stability 5"]
    nightly --> cross["cross-solver (cvc5)"]
    nightly --> bench["benchmarks vs C"]
```

This is the target, not what each PR runs: pushes and PRs run only the quick checks of §6.1, and the build and proof lanes above run on demand (ADR-0014). The PR budget is 10 minutes; anything slower runs on demand or nightly.

### 6.3 Reproducing CI locally

```sh
tools/ci/lane.sh build dev && tools/ci/lane.sh test dev && tools/ci/lane.sh codegen dev
tools/ci/lane.sh format
tools/ci/lane.sh site
tools/ci/lane.sh build release && tools/ci/lane.sh proofs   # mutation testing (§6.4)
```

### 6.4 Mutation testing

`tools/ci/lane.sh proofs` (KEEL-044, VC-002) changes each verified program in `tests/proofs/must_pass/` and the examples one place at a time and proves the result. A mutant that no longer proves is *killed*. Three mutations: a comparison flipped (`<` to `<=` and back, `==` to `!=`), an integer constant moved by one, and an invariant dropped. Lines that state a claim (`requires`, `ensures`, `assert`, `ghost`) and function signatures are not mutated: changing a claim only changes what is claimed.

Only functions with an `ensures` are scored; in the rest only the safety checks can catch a mutant, and the count is shown apart. Every survivor needs a line in `tests/proofs/mutation/triage.txt`, which is one of two kinds:

- `equivalent:` the mutant behaves as the original (a tie both branches agree on, an initial value overwritten, a redundant invariant). It is not a mutant at all and leaves the score.
- `weak:` the spec does not pin the code there. It counts against the score, and is the list of specs to strengthen.

The lane fails below 95% killed, on an untriaged survivor, and on a triage line for a mutant that no longer survives, so the file stays current. The full report is `build/mutation.json` (a CI artifact).

## 7. The manual is tested

The manual is the spec (ADR-0009), so its examples must work. Two checks enforce this (KEEL-007).

### 7.1 Manual examples become tests

A `keel` code block becomes a test when an HTML comment directly above its fence tags it. The comment is invisible on GitHub and on the site:

````markdown
<!-- test: fail:V0003 W1 -->
```keel
fn add(a: u32, b: u32) -> u32 {
    a + b
}
```
````

| Tag | The example must… | Generated ktest checks |
|---|---|---|
| `check W<n>` | pass the front end and every proof | `%{keel} prove %s --diag=json` exits 0 |
| `run W<n>` | prove, build and run successfully | `%{keel} run %s` exits 0 |
| `fail:<CODE> W<n>` | be rejected with exactly that diagnostic | `%{keel} prove %s --diag=json`, `EXPECT-CODE: <CODE>`, exit 1 |

`W<n>` is the wave whose features the example needs. `tools/manual/extract_examples.py` writes one ktest file per tagged block into the build tree, named `<page>-<n>.kl` (they are generated, never committed). CMake registers the ones whose wave is ≤ `KEEL_IMPLEMENTED_WAVE` under the ctest label **`manual`**. **Finishing a wave means raising `KEEL_IMPLEMENTED_WAVE`** in `CMakeLists.txt`, and that wave's manual examples become tests at once.

Untagged blocks are fragments, such as grammar sketches, partial snippets and error output, and are not tests. A malformed tag (unknown kind, missing wave, or a tag not directly above a ```` ```keel ```` fence) fails the smoke test `manual_examples_well_formed`.

### 7.2 No broken links

The `site` CI lane builds the site and runs `tools/site/check_links.py`, which fails on any internal link or `#anchor` that does not resolve (SITE-001).

## 8. Fuzzing

Fuzzing searches for inputs that crash a component or break one of its laws (KEEL-009).

```text
tests/fuzz/<target>/
  fuzz_<target>.cpp     LLVMFuzzerTestOneInput: run the component, abort if a law breaks
  corpus/               seed inputs (committed): seed-* generated, the rest hand-written
  regressions/          minimized crash inputs (committed, never deleted)
  keel.dict             lex and parse: every keyword and operator, for libFuzzer -dict (generated)
```

- **Two builds of every target.** In the `fuzz` preset (Clang, `-fsanitize=fuzzer,address,undefined`) the target is a libFuzzer binary. In **every other build** the same source links a tiny standalone `main`, and ctest **replays** `corpus/` and `regressions/` through it as the smoke test `fuzz_replay_<target>` (law FUZZ-001). A crash found once stays tested on every PR, every compiler and every sanitizer configuration.
- **Targets assert laws, not just "no crash".** For example, `fuzz_source_map` checks SUP-003 and SUP-004 on arbitrary bytes, and `fuzz_diag_render` checks DIAG-004 and DIAG-006.
- **Seeds come from the repository's own Keel** (KEEL-019). `tools/fuzz/seed_corpus.py --write` copies every example, every ```` ```keel ```` block in the manual and every `.kl` input under `tests/regress/` into the lex and parse corpora as `seed-*` files, and writes `keel.dict` from the lexer's token tables. `fuzz_seeds_are_current` (FUZZ-003) fails when a new example or manual block is not yet a seed, so the fuzzer always starts from the newest syntax. Hand-written seeds (`deep-nesting.kl`, the lexer's error cases) have other names and are left alone.
- **Nightly.** `.github/workflows/nightly.yml` fuzzes each target for 10 minutes. An input that crashes, hangs or exhausts memory is uploaded as an artifact and filed as a `fuzz-crash` issue, one per distinct input: a recurring crash gets a comment on its open issue, not a new one (`tools/ci/lane.sh report_crash`, FUZZ-002). Run it locally with `tools/ci/lane.sh fuzz <target> [seconds|<n>m]`.
- **Long runs.** `.github/workflows/fuzz-long.yml` is started by hand and fuzzes one target for up to 330 minutes. The W2 exit gate is 24 hours of cumulative fuzzing of each of lex and parse without a crash. Each run's hours go into the DEVLOG until the gate is met.
- **New targets** start as a copy of `tests/fuzz/source_map/` and one `keel_add_fuzzer(...)` line. The lexer target (`tests/fuzz/lex/`, LEX-003) arrived with KEEL-010 and the parser target (PARSE-001 to 004) with KEEL-012; KEEL-019 gave both their seeds, dictionary and crash filing.
- **Shared oracles.** When a law needs an independent checker, it lives in `tests/harness/` (e.g. `lex_oracle.h`) and both the property test and the fuzz target use it, so they check the same thing.
- **Crash triage** is a fixed procedure in `living/BUGS_AND_MITIGATIONS.md`.
