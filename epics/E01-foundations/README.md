---
title: "E01: Foundations and Process"
section: epics
summary: "A repository where doing the right thing is the easy thing: reproducible builds, CI, test harnesses, docs pipeline and living documents."
---

# E01: Foundations and Process

**Goal:** A repository where doing the right thing is the easy thing: reproducible builds, CI, test harnesses, docs pipeline and living documents.

## User stories

- **US-01.1**: As a language contributor, I want to clone and build with one command, so that I can start contributing in minutes.
- **US-01.2**: As a maintainer, I want CI to run every test lane on every PR, so that regressions never reach main.
- **US-01.3**: As a contributor, I want laws for each component expressed as executable properties from day one, so that the move to proofs is mechanical later.
- **US-01.4**: As an adopter, I want a docs site built from the same markdown as the repo, so that the docs are always current.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-001](KEEL-001-repository-skeleton-and-cmake-presets.md) | Repository skeleton and CMake presets | W0 | S0.1 | – |
| [KEEL-002](KEEL-002-ci-pipeline.md) | CI pipeline | W0 | S0.1 | KEEL-001 |
| [KEEL-003](KEEL-003-support-arena-interner-span-sourcemap-result.md) | support/: Arena, Interner, Span, SourceMap, Result | W0 | S0.2 | KEEL-001 |
| [KEEL-004](KEEL-004-diag-diagnostic-diagsink-human-and-json-renderer.md) | diag/: Diagnostic, DiagSink, Human and JSON renderers | W0 | S0.2 | KEEL-003 |
| [KEEL-005](KEEL-005-ktest-regression-and-smoke-test-runner.md) | ktest: regression and smoke test runner | W0 | S0.3 | KEEL-001 |
| [KEEL-006](KEEL-006-unit-and-property-test-setup.md) | Unit and property test setup | W0 | S0.3 | KEEL-003 |
| [KEEL-009](KEEL-009-fuzzing-scaffolding.md) | Fuzzing scaffolding | W0 | S0.3 | KEEL-001 |
| [KEEL-007](KEEL-007-docs-site-pipeline-and-manual-example-extraction.md) | Docs site pipeline and manual example extraction | W0 | S0.4 | KEEL-002 |
| [KEEL-008](KEEL-008-living-documents-and-definition-of-done.md) | Living documents and Definition of Done | W0 | S0.4 | KEEL-002 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_001["KEEL-001: Repository skeleton and CMake pres"]
    KEEL_002["KEEL-002: CI pipeline"]
    KEEL_003["KEEL-003: support/: Arena, Interner, Span, S"]
    KEEL_004["KEEL-004: diag/: Diagnostic, DiagSink, Human"]
    KEEL_005["KEEL-005: ktest: regression and smoke test r"]
    KEEL_006["KEEL-006: Unit and property test setup"]
    KEEL_009["KEEL-009: Fuzzing scaffolding"]
    KEEL_007["KEEL-007: Docs site pipeline and manual exam"]
    KEEL_008["KEEL-008: Living documents and Definition of"]
    KEEL_001 --> KEEL_002
    KEEL_001 --> KEEL_003
    KEEL_003 --> KEEL_004
    KEEL_001 --> KEEL_005
    KEEL_003 --> KEEL_006
    KEEL_001 --> KEEL_009
    KEEL_002 --> KEEL_007
    KEEL_002 --> KEEL_008
```
