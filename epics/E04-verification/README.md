---
title: "E04: Verification Engine"
section: epics
summary: "Generate sound verification conditions, discharge them quickly and predictably, and explain failures with counterexamples."
---

# E04: Verification Engine

**Goal:** Generate sound verification conditions, discharge them quickly and predictably, and explain failures with counterexamples.

## User stories

- **US-04.1**: As a Keel programmer, I want my `requires`/`ensures` proven at compile time, so that if it compiles, the laws hold.
- **US-04.2**: As a Keel programmer, I want overflow, bounds and division checked by proof, so that my code has no undefined behaviour and no run-time checks.
- **US-04.3**: As a Keel programmer, I want a counterexample when a proof fails, so that I see the input that breaks my code.
- **US-04.4**: As an AI agent, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop.
- **US-04.5**: As a maintainer, I want evidence that the prover is sound, so that users can trust a green build.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-030](KEEL-030-logic-solver-agnostic-formula-ir.md) | logic/: solver-agnostic formula IR | W1 | S1.3 | KEEL-003 |
| [KEEL-031](KEEL-031-isolver-z3solver-and-conformance-suite.md) | ISolver, Z3Solver and conformance suite | W1 | S1.3 | KEEL-030 |
| [KEEL-032](KEEL-032-vc-generation-straight-line-code-requires-ensure.md) | VC generation: straight-line code, requires/ensures, calls | W1 | S1.3 | KEEL-022, KEEL-023, KEEL-031 |
| [KEEL-033](KEEL-033-safety-obligations-overflow-division-casts-shift.md) | Safety obligations: overflow, division, casts, shifts | W1 | S1.4 | KEEL-032 |
| [KEEL-034](KEEL-034-counterexample-mapping.md) | Counterexample mapping | W1 | S1.4 | KEEL-033 |
| [KEEL-036](KEEL-036-loops-invariants-havoc-termination.md) | Loops: invariants, havoc, termination | W2 | S2.2 | KEEL-024, KEEL-033 |
| [KEEL-037](KEEL-037-arrays-slices-bounds-and-quantifiers.md) | Arrays, slices, bounds and quantifiers | W2 | S2.2 | KEEL-036 |
| [KEEL-035](KEEL-035-proof-engine-parallel-scheduling-timeouts-determ.md) | Proof engine: parallel scheduling, timeouts, determinism | W2 | S2.3 | KEEL-032 |
| [KEEL-038](KEEL-038-proof-cache.md) | Proof cache | W2 | S2.3 | KEEL-035 |
| [KEEL-039](KEEL-039-explain-timings-smt-out.md) | --explain, --timings, --smt-out | W2 | S2.3 | KEEL-035 |
| [KEEL-044](KEEL-044-soundness-corpora-and-mutation-testing.md) | Soundness corpora and mutation testing | W2 | S2.4 | KEEL-037 |
| [KEEL-040](KEEL-040-datatype-encoding-and-invariants.md) | Datatype encoding and invariants | W3 | S3.2 | KEEL-026, KEEL-037 |
| [KEEL-041](KEEL-041-spec-fn-laws-lemmas-ghost-code-opacity.md) | spec fn, laws, lemmas, ghost code, opacity | W3 | S3.2 | KEEL-040, KEEL-018 |
| [KEEL-042](KEEL-042-mut-in-proofs.md) | &mut in proofs | W4 | S4.1 | KEEL-072, KEEL-041 |
| [KEEL-043](KEEL-043-proof-stability-and-cvc5-cross-check.md) | Proof stability and cvc5 cross-check | W6 | S6.3 | KEEL-038 |
| [KEEL-139](KEEL-139-fast-proofs-of-large-structs.md) | Fast proofs of functions on large structs | W7 | S7.3 | KEEL-136 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_030["KEEL-030: logic/: solver-agnostic formula IR"]
    KEEL_031["KEEL-031: ISolver, Z3Solver and conformance "]
    KEEL_032["KEEL-032: VC generation: straight-line code,"]
    KEEL_033["KEEL-033: Safety obligations: overflow, divi"]
    KEEL_034["KEEL-034: Counterexample mapping"]
    KEEL_036["KEEL-036: Loops: invariants, havoc, terminat"]
    KEEL_037["KEEL-037: Arrays, slices, bounds and quantif"]
    KEEL_035["KEEL-035: Proof engine: parallel scheduling,"]
    KEEL_038["KEEL-038: Proof cache"]
    KEEL_039["KEEL-039: --explain, --timings, --smt-out"]
    KEEL_044["KEEL-044: Soundness corpora and mutation tes"]
    KEEL_040["KEEL-040: Datatype encoding and invariants"]
    KEEL_041["KEEL-041: spec fn, laws, lemmas, ghost code,"]
    KEEL_042["KEEL-042: &mut in proofs"]
    KEEL_043["KEEL-043: Proof stability and cvc5 cross-che"]
    KEEL_139["KEEL-139: Fast proofs of functions on large "]
    KEEL_003(["KEEL-003"]) -.-> KEEL_030
    KEEL_030 --> KEEL_031
    KEEL_022(["KEEL-022"]) -.-> KEEL_032
    KEEL_023(["KEEL-023"]) -.-> KEEL_032
    KEEL_031 --> KEEL_032
    KEEL_032 --> KEEL_033
    KEEL_033 --> KEEL_034
    KEEL_024(["KEEL-024"]) -.-> KEEL_036
    KEEL_033 --> KEEL_036
    KEEL_036 --> KEEL_037
    KEEL_032 --> KEEL_035
    KEEL_035 --> KEEL_038
    KEEL_035 --> KEEL_039
    KEEL_037 --> KEEL_044
    KEEL_026(["KEEL-026"]) -.-> KEEL_040
    KEEL_037 --> KEEL_040
    KEEL_040 --> KEEL_041
    KEEL_018(["KEEL-018"]) -.-> KEEL_041
    KEEL_072(["KEEL-072"]) -.-> KEEL_042
    KEEL_041 --> KEEL_042
    KEEL_038 --> KEEL_043
    KEEL_136(["KEEL-136"]) -.-> KEEL_139
```
