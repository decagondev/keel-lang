# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Keel is a proof-carrying systems language. `compiler/` is the stage-0 compiler, written in C++20 (`keel`). It lexes, parses, resolves and type-checks `.kl` source, checks ownership, generates verification conditions and proves them with Z3 (cvc5 optional), erases ghost code, and emits C11 for the system C compiler. `keelc/` is the self-hosted compiler, written in Keel (Wave 7). Each of its stages is diffed against the C++ one. **`AGENTS.md` holds the mandatory workflow rules: follow them.**

The README's "Status: Wave 0" line is stale. `KEEL_IMPLEMENTED_WAVE` in `CMakeLists.txt` is 5, and current work is W7 (self-hosting). The newest `living/DEVLOG.md` entry shows where things stand.

## Build and test

The toolchain is GCC ≥ 11 or Clang ≥ 14 only (no MSVC), plus CMake ≥ 3.25, Ninja and Z3 4.13.x (ADR-0012). Tests run commands through `/bin/sh`, and `tools/ci/lane.sh` is bash. Prerequisites are covered in `docs/06-engineering-standards.md` §3a.

**On this Windows machine, split the work by tool:**
- **Builds, tests, lanes and anything that runs the compiler:** always in WSL, for example `wsl bash -lc 'cd /mnt/c/Users/tom/Documents/languages/keel-lang-fixed && cmake --preset dev ...'`. Never build from PowerShell or Git Bash.
- **Git (status, commit, push, branches, PRs with `gh`):** always from PowerShell on Windows, never from inside WSL.

```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
# Presets: dev, release, asan-ubsan, coverage, fuzz. Build dirs: build/<preset>.
# If Z3 comes from pip: -DZ3_ROOT=$(python3 -c "import z3,os;print(os.path.dirname(z3.__file__))")
# Put machine-specific settings in a git-ignored CMakeUserPresets.json, never in CMakePresets.json.
```

Run part of the suite:

```sh
ctest --preset dev -L smoke            # labels: smoke regress unit prop proofs run selfhost manual smt-replay cbmc boot bench
ctest --preset dev -R 'regress/types/' # one area, or one file: -R 'regress/parse/foo.kl'
build/dev/tools/ktest/ktest -D keel=build/dev/bin/keel <test-file>   # ktest directly; substitutions are listed in KEEL_KTEST_DEFS
RC_PARAMS="reproduce=..." ctest --preset dev -R <LAW-ID>   # replay a failing RapidCheck law
```

- **Slow tests:** `selfhost/build-keelc` proves 4,500+ obligations and takes about 15 minutes, or over an hour when sanitized. The `selfhost/*-diff` tests depend on it through a fixture, and `proofs/` and `run/` take minutes. During iteration, run only the relevant labels or regexes.
- **Reproduce CI:** run `tools/ci/lane.sh build <preset> && tools/ci/lane.sh test <preset>`, plus `tools/ci/lane.sh format` (clang-format) and `tools/ci/lane.sh living`. Other lanes are `site`, `fuzz <target> [s]`, `cross`, `bench` and `boot`.
- **What CI runs:** PRs and pushes run only `format` and `living` (`ci.yml`, gated by `ci-ok`). The build, test, proof and site jobs are in `full.yml` and run only when started by hand (ADR-0014), so run the suite locally in WSL before pushing.
- **Docs site:** `python3 tools/site/build.py` writes `site/`, which is git-ignored. `pages.yml` rebuilds and publishes it on every merge to `main`.
- **Golden files:** update them with `ktest --update ...`, then **read every changed golden line by line** before committing (BUG-0007).

## Architecture

- **Pipeline** (`docs/architecture/00-overview.md`): lex → parse (AST) → resolve → types (typed HIR) → own → vc (`logic` formula IR) → proof (scheduler, cache, counterexamples) ↔ smt (`ISolver`: Z3/cvc5) → erase → cgen (C11) → cc. Every stage reports through `DiagSink` and keeps going where it safely can. An error barrier stops later stages from running on invalid input.
- **One library per directory** in `compiler/<lib>/`. Each has one public header, `include/keel/<lib>.h`, and is defined by one `keel_add_library(...)` call.
- **Layering is enforced by the build.** `cmake/KeelLayers.cmake` encodes the dependency diagram, so an edge it does not allow fails at configure time. An upward `#include` fails to compile, because each library sees only its dependencies' include directories. Laws LAYER-001 to LAYER-003 are checked under `ctest -L smoke`. A new edge must update both `KeelLayers.cmake` and the diagram in `00-overview.md`, in the same PR.
- **Composition root:** only `driver` (and `lsp`, which reuses it) may name concrete implementations such as `Z3Solver`. `smt` knows nothing about Keel and speaks only the `logic` IR.
- **Compiler build flags:** compiler libraries build with `-fno-exceptions -fno-rtti` (ADR-0010). Warnings are errors in every preset (`-Wconversion`, `-Wsign-conversion`, `-Wold-style-cast`, …): fix a warning, don't suppress it.
- **Other top-level directories:**
  - `std/*.kl` is the standard library, written in Keel and embedded in the compiler. `std/<name>.kl` is module `std.<name>`.
  - `rt/` is the C runtime. `keel_rt_free.c` is proven with CBMC.
  - `keelc/` is the self-hosted compiler. It ports C++ stages function for function, with nothing trusted, and is validated by the `tests/selfhost/*-diff.ktest` differentials (via `tools/selfhost/lexdiff.py`).
- **Trusted computing base:** `compiler/vc`, `compiler/logic`, `compiler/smt`, `compiler/cgen` and `rt` need two reviewers.

## Tests

`tests/README.md` describes the layout:

| Directory | Contents |
|---|---|
| `smoke/` | Guardrails |
| `regress/<area>/` | One `.kl`/`.ktest` per bug or diagnostic, picked up automatically with no CMake edit |
| `unit/` | doctest |
| `prop/` | RapidCheck `LAW("ID", ...)` |
| `proofs/` | must_pass and must_fail corpus |
| `run/` | Differential C builds |
| `fuzz/` | Fuzz targets |
| `selfhost/` | keelc differentials |

- **ktest directives** (`manual/ktest.1.md`): `RUN:`, `EXPECT-EXIT:`, `EXPECT-OUT:`, `EXPECT-OUT-FILE:`, `EXPECT-CODE: V0003 @ 2:5` and `XFAIL: KEEL-nnn`. Substitutions include `%{keel}`, `%s` and `%t`.
- **Ledger:** every `LAW` ID needs a row in `living/ASSURANCE_LEDGER.md`. The `ledger_is_consistent` test fails on any mismatch, including a renamed or deleted test that a row still names.
- **Manual examples:** examples in `manual/*.md` are extracted and run as tests (label `manual`). The manual is the spec.
- **Test inputs:** inputs must not be shaped like a bug's output. Mutate buffers after handing them over, shuffle and grow containers (BUG-0005, BUG-0008). Mutation-test each new law or guardrail once.

## Workflow and CI rules

- **Ticket order:** work from `epics/` in wave and slice order. Write the manual page first, then the laws and tests, then the implementation (`CONTRIBUTING.md`).
- **DEVLOG entry:** any change to `compiler/`, `std/`, `rt/`, `tools/` or `cmake/` must add a `living/DEVLOG.md` entry, newest first, with a `## YYYY-MM-DD: KEEL-nnn ...` heading and a `**Learned:**` line. CI enforces this (`tools/ci/check_living_docs.py`).
- **Other living docs:** update CHANGELOG, BUGS_AND_MITIGATIONS and the ledger as applicable. Every bug fix gets a regression test in `tests/regress/`.
- **Commits and PRs:** titles are `KEEL-123: imperative summary`, and branches are `KEEL-123-short-name`. Keep PRs under about 400 changed lines.
- **No unsound shortcuts:** there is no skip-proofs flag, and `unknown` counts as failure. Never weaken a law, an `ensures` or a test, and never add `trusted`, `assume` or `@may_diverge`, without human approval.
- **Commands in docs:** every command written into a doc must actually be run (BUG-0009).
