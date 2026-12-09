---
title: "E05: Code Generation, Driver and Runtime"
section: epics
summary: "Turn proven HIR into readable, UB-free C, drive the whole pipeline through a clean CLI, and run the result."
---

# E05: Code Generation, Driver and Runtime

**Goal:** Turn proven HIR into readable, UB-free C, drive the whole pipeline through a clean CLI, and run the result.

## User stories

- **US-05.1**: As a Keel programmer, I want `keel run` to build and execute my program, so that I get a working binary in one step.
- **US-05.2**: As a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb.
- **US-05.3**: As a CI engineer, I want stable exit codes and a project file, so that builds are scriptable.
- **US-05.4**: As a Keel programmer, I want built-in test blocks, so that I have smoke tests next to my code.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-050](KEEL-050-keel-binary-version-help-subcommand-dispatch.md) | `keel` binary: --version, --help, subcommand dispatch | W0 | S0.1 | KEEL-001 |
| [KEEL-051](KEEL-051-pass-pipeline-and-error-barrier.md) | Pass pipeline and error barrier | W1 | S1.1 | KEEL-050, KEEL-004 |
| [KEEL-052](KEEL-052-ghost-eraser.md) | Ghost eraser | W1 | S1.5 | KEEL-023 |
| [KEEL-053](KEEL-053-c-backend-functions-integers-control-flow.md) | C backend: functions, integers, control flow | W1 | S1.5 | KEEL-052 |
| [KEEL-054](KEEL-054-cc-invocation-hosted-rt-shim-keel-build-run.md) | cc invocation, hosted rt shim, keel build/run | W1 | S1.5 | KEEL-053 |
| [KEEL-056](KEEL-056-c-backend-loops-arrays-slices.md) | C backend: loops, arrays, slices | W2 | S2.1 | KEEL-053, KEEL-024 |
| [KEEL-058](KEEL-058-differential-and-sanitizer-lanes-for-generated-c.md) | Differential and sanitizer lanes for generated C | W2 | S2.4 | KEEL-056, KEEL-005 |
| [KEEL-055](KEEL-055-keel-toml-keel-new-project-discovery.md) | keel.toml, keel new, project discovery | W2 | S2.5 | KEEL-054 |
| [KEEL-057](KEEL-057-c-backend-structs-enums-match.md) | C backend: structs, enums, match | W3 | S3.4 | KEEL-056, KEEL-026 |
| [KEEL-059](KEEL-059-paranoid-build-mode.md) | --paranoid build mode | W3 | S3.4 | KEEL-057 |
| [KEEL-060](KEEL-060-keel-test-test-blocks.md) | keel test: test blocks | W3 | S3.4 | KEEL-057 |
| [KEEL-061](KEEL-061-benchmark-suite-vs-c.md) | Benchmark suite vs C | W6 | S6.3 | KEEL-057 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_050["KEEL-050: `keel` binary: --version, --help, "]
    KEEL_051["KEEL-051: Pass pipeline and error barrier"]
    KEEL_052["KEEL-052: Ghost eraser"]
    KEEL_053["KEEL-053: C backend: functions, integers, co"]
    KEEL_054["KEEL-054: cc invocation, hosted rt shim, kee"]
    KEEL_056["KEEL-056: C backend: loops, arrays, slices"]
    KEEL_058["KEEL-058: Differential and sanitizer lanes f"]
    KEEL_055["KEEL-055: keel.toml, keel new, project disco"]
    KEEL_057["KEEL-057: C backend: structs, enums, match"]
    KEEL_059["KEEL-059: --paranoid build mode"]
    KEEL_060["KEEL-060: keel test: test blocks"]
    KEEL_061["KEEL-061: Benchmark suite vs C"]
    KEEL_001(["KEEL-001"]) -.-> KEEL_050
    KEEL_050 --> KEEL_051
    KEEL_004(["KEEL-004"]) -.-> KEEL_051
    KEEL_023(["KEEL-023"]) -.-> KEEL_052
    KEEL_052 --> KEEL_053
    KEEL_053 --> KEEL_054
    KEEL_053 --> KEEL_056
    KEEL_024(["KEEL-024"]) -.-> KEEL_056
    KEEL_056 --> KEEL_058
    KEEL_005(["KEEL-005"]) -.-> KEEL_058
    KEEL_054 --> KEEL_055
    KEEL_056 --> KEEL_057
    KEEL_026(["KEEL-026"]) -.-> KEEL_057
    KEEL_057 --> KEEL_059
    KEEL_057 --> KEEL_060
    KEEL_057 --> KEEL_061
```
