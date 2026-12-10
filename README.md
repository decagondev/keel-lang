---
title: Keel
section: root
summary: A proof-carrying systems programming language. If it compiles, the laws hold.
---

# Keel

> **A systems language where the rules are written next to the code and proven by the compiler.** Proofs cost nothing at run time. If it compiles, the laws hold.

```keel
fn add(a: u32, b: u32) -> u32
    requires a + b <= u32.MAX
    ensures result == a + b
= a + b
```

**Status:** Wave 0 in progress. The design, the manual (which serves as the spec) and the build plan are complete. The build skeleton is in place (KEEL-001).

## What's here

| Path | What |
|---|---|
| [`docs/`](docs/README.md) | Problem statement, principles, architecture (with diagrams), PRD, testing strategy, ADRs |
| [`manual/`](manual/README.md) | Man-page style manual: language, commands, std library. **This is the spec.** |
| [`epics/`](epics/README.md) | 11 epics, 96 tickets with subtasks, ordered by wave and slice |
| [`living/`](living/DEVLOG.md) | Devlog, bugs and mitigations, assurance ledger, risks, open questions, changelog, glossary |
| [`examples/`](examples/README.md) | Example programs, from hello world to a bootable kernel |
| [`compiler/`](compiler/README.md) | Stage-0 C++20 compiler: one library per stage, layering enforced by the build |
| `std/`, `rt/`, `tests/` | Standard library, C runtime and tests. Fill in from Wave 0 onwards |
| `site/` | Generated HTML docs and devlog site: not committed. Build it locally (below), or read it at [decagondev.github.io/keel-lang](https://decagondev.github.io/keel-lang/), rebuilt on every merge to `main` |
| `tools/site/`, `tools/ci/` | The site generator, and the CI lanes plus branch-protection script |

## Read in this order

1. [Problem Statement](docs/00-problem-statement.md)
2. [Principles](docs/01-principles.md)
3. [Architecture Overview](docs/architecture/00-overview.md)
4. [PRD](docs/03-prd.md)
5. [keel-tour(7)](manual/keel-tour.7.md)
6. [Epics](epics/README.md): start with KEEL-001

## Build the compiler

```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

CI runs the same lanes via `tools/ci/lane.sh` (see [tools/ci](tools/ci/README.md)). After the first push, run `tools/ci/protect-main.sh <owner/repo>` once so that only green PRs can merge.

Prerequisites and Z3 installation are covered in [Engineering Standards §3a](docs/06-engineering-standards.md#3a-building).

## Build the docs site

```sh
pip install markdown
python3 tools/site/build.py        # writes site/
open site/index.html               # or xdg-open
```

## The plan in one picture

```mermaid
flowchart LR
    W0["W0 Foundations"] --> W1["W1 Hello, Proof"] --> W2["W2 Loops and Arrays"] --> W3["W3 Data and Laws"] --> W4["W4 Ownership and Generics"] --> W5["W5 Systems Layer"] --> W6["W6 Tooling and Std"] --> W7["W7 Self-Hosting"] --> W8["W8 Concurrency and Kernel"]
```

Proofs arrive in **Wave 1**, in the very first slice that produces a binary.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). In short: pick the lowest-wave open ticket, write the man page first, write the laws as tests, implement, prove, update the living docs, then open a PR.

## Name

"Keel" is a placeholder. To rename, search and replace `Keel`/`keel` and the `.kl` extension.
