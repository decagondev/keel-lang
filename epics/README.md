---
title: Epics and Tickets
section: epics
summary: Every epic, its tickets, and the order to build them.
---

# Epics and Tickets

Each epic folder has a README (goal, stories, ticket table, dependency graph) and one file per ticket with subtasks you can tick off. Tickets are ordered by **wave**, then **slice**. Build them in that order.

**Workflow for every ticket:** read it, write the man page first, write the laws and tests, implement, prove, update the living docs, then open a PR. See [Living Documents](../docs/05-living-documents.md).

| Epic | Name | Tickets | Waves |
|---|---|---|---|
| [E01](E01-foundations/README.md) | Foundations and Process | 9 | W0 |
| [E02](E02-front-end/README.md) | Front End: Lexer and Parser | 10 | W1, W2, W3 |
| [E03](E03-semantics/README.md) | Semantic Analysis | 9 | W1, W2, W3, W4 |
| [E04](E04-verification/README.md) | Verification Engine | 16 | W1, W2, W3, W4, W6, W7 |
| [E05](E05-backend/README.md) | Code Generation, Driver and Runtime | 12 | W0, W1, W2, W3, W6 |
| [E06](E06-ownership/README.md) | Ownership and Memory | 7 | W4, W7 |
| [E07](E07-systems/README.md) | Systems Layer | 9 | W5 |
| [E08](E08-stdlib/README.md) | Standard Library | 7 | W1, W3, W4, W6 |
| [E09](E09-tooling/README.md) | Developer Tooling | 6 | W2, W6 |
| [E10](E10-self-hosting/README.md) | Self-Hosting | 11 | W7 |
| [E11](E11-concurrency-kernel/README.md) | Concurrency, Effects and Kernel | 5 | W8 |

**Total: 97 tickets.**

## Build order by wave

### W0: Foundations

- **S0.1 Buildable skeleton**: [KEEL-001](E01-foundations/KEEL-001-repository-skeleton-and-cmake-presets.md), [KEEL-002](E01-foundations/KEEL-002-ci-pipeline.md), [KEEL-050](E05-backend/KEEL-050-keel-binary-version-help-subcommand-dispatch.md)
- **S0.2 Foundation libraries**: [KEEL-003](E01-foundations/KEEL-003-support-arena-interner-span-sourcemap-result.md), [KEEL-004](E01-foundations/KEEL-004-diag-diagnostic-diagsink-human-and-json-renderer.md)
- **S0.3 Test harness**: [KEEL-005](E01-foundations/KEEL-005-ktest-regression-and-smoke-test-runner.md), [KEEL-006](E01-foundations/KEEL-006-unit-and-property-test-setup.md), [KEEL-009](E01-foundations/KEEL-009-fuzzing-scaffolding.md)
- **S0.4 Docs and process**: [KEEL-007](E01-foundations/KEEL-007-docs-site-pipeline-and-manual-example-extraction.md), [KEEL-008](E01-foundations/KEEL-008-living-documents-and-definition-of-done.md)

### W1: Hello, Proof

- **S1.1 Parse a function**: [KEEL-010](E02-front-end/KEEL-010-lexer-tokens-literals-comments.md), [KEEL-011](E02-front-end/KEEL-011-newline-statement-termination.md), [KEEL-012](E02-front-end/KEEL-012-parser-items-params-types-contracts-blocks.md), [KEEL-013](E02-front-end/KEEL-013-pratt-expressions-and-chained-comparisons.md), [KEEL-014](E02-front-end/KEEL-014-ast-printer-and-round-trip-property.md), [KEEL-051](E05-backend/KEEL-051-pass-pipeline-and-error-barrier.md)
- **S1.2 Type a function**: [KEEL-015](E02-front-end/KEEL-015-parser-error-recovery.md), [KEEL-020](E03-semantics/KEEL-020-resolver-scopes-and-defids-single-module.md), [KEEL-021](E03-semantics/KEEL-021-type-checker-core.md), [KEEL-023](E03-semantics/KEEL-023-hir-and-hir-validator.md)
- **S1.3 Prove a contract**: [KEEL-022](E03-semantics/KEEL-022-modes-exec-vs-spec-mathematical-arithmetic-in-sp.md), [KEEL-030](E04-verification/KEEL-030-logic-solver-agnostic-formula-ir.md), [KEEL-031](E04-verification/KEEL-031-isolver-z3solver-and-conformance-suite.md), [KEEL-032](E04-verification/KEEL-032-vc-generation-straight-line-code-requires-ensure.md)
- **S1.4 Prove safety**: [KEEL-033](E04-verification/KEEL-033-safety-obligations-overflow-division-casts-shift.md), [KEEL-034](E04-verification/KEEL-034-counterexample-mapping.md)
- **S1.5 Run it**: [KEEL-052](E05-backend/KEEL-052-ghost-eraser.md), [KEEL-053](E05-backend/KEEL-053-c-backend-functions-integers-control-flow.md), [KEEL-054](E05-backend/KEEL-054-cc-invocation-hosted-rt-shim-keel-build-run.md), [KEEL-094](E08-stdlib/KEEL-094-std-io-minimal-print-println.md)

### W2: Loops and Arrays

- **S2.1 Loops and arrays compile**: [KEEL-016](E02-front-end/KEEL-016-syntax-loops-arrays-ranges-quantifiers.md), [KEEL-024](E03-semantics/KEEL-024-types-arrays-slices-ranges-for-desugaring.md), [KEEL-056](E05-backend/KEEL-056-c-backend-loops-arrays-slices.md)
- **S2.2 Loops and arrays prove**: [KEEL-036](E04-verification/KEEL-036-loops-invariants-havoc-termination.md), [KEEL-037](E04-verification/KEEL-037-arrays-slices-bounds-and-quantifiers.md)
- **S2.3 Fast, explainable proofs**: [KEEL-035](E04-verification/KEEL-035-proof-engine-parallel-scheduling-timeouts-determ.md), [KEEL-038](E04-verification/KEEL-038-proof-cache.md), [KEEL-039](E04-verification/KEEL-039-explain-timings-smt-out.md), [KEEL-103](E09-tooling/KEEL-103-keel-explain-and-the-errors-manual.md)
- **S2.4 Trust the prover**: [KEEL-019](E02-front-end/KEEL-019-lexer-and-parser-fuzz-targets.md), [KEEL-044](E04-verification/KEEL-044-soundness-corpora-and-mutation-testing.md), [KEEL-058](E05-backend/KEEL-058-differential-and-sanitizer-lanes-for-generated-c.md)
- **S2.5 Projects**: [KEEL-055](E05-backend/KEEL-055-keel-toml-keel-new-project-discovery.md)

### W3: Data and Laws

- **S3.1 Data types**: [KEEL-017](E02-front-end/KEEL-017-syntax-struct-enum-match-patterns-type-aliases-i.md), [KEEL-018](E02-front-end/KEEL-018-syntax-spec-fn-law-lemma-ghost-reveal-by.md), [KEEL-026](E03-semantics/KEEL-026-types-structs-enums-match-refinements.md)
- **S3.2 Specs and laws**: [KEEL-040](E04-verification/KEEL-040-datatype-encoding-and-invariants.md), [KEEL-041](E04-verification/KEEL-041-spec-fn-laws-lemmas-ghost-code-opacity.md), [KEEL-096](E08-stdlib/KEEL-096-std-spec-seq-set-map-lemma-library.md)
- **S3.3 Modules and core std**: [KEEL-025](E03-semantics/KEEL-025-modules-use-pub-multi-file-prelude.md), [KEEL-090](E08-stdlib/KEEL-090-std-core-std-option-std-result.md)
- **S3.4 Run data programs**: [KEEL-057](E05-backend/KEEL-057-c-backend-structs-enums-match.md), [KEEL-059](E05-backend/KEEL-059-paranoid-build-mode.md), [KEEL-060](E05-backend/KEEL-060-keel-test-test-blocks.md)

### W4: Ownership and Generics

- **S4.1 Borrow checker**: [KEEL-042](E04-verification/KEEL-042-mut-in-proofs.md), [KEEL-070](E06-ownership/KEEL-070-kir-lowering.md), [KEEL-071](E06-ownership/KEEL-071-init-and-move-analysis.md), [KEEL-072](E06-ownership/KEEL-072-borrow-checking-with-second-class-references.md), [KEEL-075](E06-ownership/KEEL-075-independent-ownership-validator.md)
- **S4.2 Heap**: [KEEL-073](E06-ownership/KEEL-073-drop-elaboration.md), [KEEL-074](E06-ownership/KEEL-074-alloc-box-vec.md)
- **S4.3 Generic code**: [KEEL-027](E03-semantics/KEEL-027-generics-and-monomorphization.md), [KEEL-028](E03-semantics/KEEL-028-traits-with-laws.md), [KEEL-126](E02-front-end/KEEL-126-split-gt-eq-after-type-arguments.md)
- **S4.4 Verified std algorithms**: [KEEL-091](E08-stdlib/KEEL-091-std-num-and-std-mem.md), [KEEL-092](E08-stdlib/KEEL-092-std-slice-verified-algorithms.md)

### W5: Systems Layer

- **S5.1 Trusted boundary**: [KEEL-080](E07-systems/KEEL-080-trusted-fn-trusted-blocks-assume-raw-pointers.md), [KEEL-081](E07-systems/KEEL-081-extern-c-ffi.md)
- **S5.2 Hardware control**: [KEEL-082](E07-systems/KEEL-082-inline-assembly.md), [KEEL-083](E07-systems/KEEL-083-layout-attributes.md), [KEEL-088](E07-systems/KEEL-088-bitvector-proof-mode.md), [KEEL-125](E03-semantics/KEEL-125-const-generic-parameters.md)
- **S5.3 Freestanding**: [KEEL-084](E07-systems/KEEL-084-freestanding-target-cbmc-verified-rt.md), [KEEL-085](E07-systems/KEEL-085-std-mmio-reg-t.md)
- **S5.4 Boot**: [KEEL-086](E07-systems/KEEL-086-bootable-hello-kernel-in-qemu.md), [KEEL-087](E07-systems/KEEL-087-keel-audit.md)

### W6: Tooling and Std

- **S6.1 Editor experience**: [KEEL-100](E09-tooling/KEEL-100-keel-fmt.md), [KEEL-101](E09-tooling/KEEL-101-keel-doc.md), [KEEL-102](E09-tooling/KEEL-102-keel-lsp-mvp.md)
- **S6.2 Std for real programs**: [KEEL-093](E08-stdlib/KEEL-093-std-str-utf-8-views-and-parsing.md), [KEEL-095](E08-stdlib/KEEL-095-std-map-verified-hashmap.md)
- **S6.3 Assurance and agents**: [KEEL-043](E04-verification/KEEL-043-proof-stability-and-cvc5-cross-check.md), [KEEL-061](E05-backend/KEEL-061-benchmark-suite-vs-c.md), [KEEL-104](E09-tooling/KEEL-104-sarif-renderer.md), [KEEL-105](E09-tooling/KEEL-105-agent-kit.md)

### W7: Self-Hosting

- **S7.1 Self-host the lexer**: [KEEL-110](E10-self-hosting/KEEL-110-self-hosting-gap-audit.md), [KEEL-111](E10-self-hosting/KEEL-111-port-lexer-to-keel.md)
- **S7.2 Self-host the front end**: [KEEL-112](E10-self-hosting/KEEL-112-port-parser-to-keel.md), [KEEL-113](E10-self-hosting/KEEL-113-port-resolver.md), [KEEL-136](E10-self-hosting/KEEL-136-port-type-checker.md), [KEEL-138](E10-self-hosting/KEEL-138-port-lowering-to-hir.md), [KEEL-137](E10-self-hosting/KEEL-137-port-ownership-checks.md), [KEEL-128](E08-stdlib/KEEL-128-hash-and-ord-for-str.md), [KEEL-132](E08-stdlib/KEEL-132-map-with-owned-values.md), [KEEL-134](E08-stdlib/KEEL-134-laws-proven-by-lemmas.md), [KEEL-135](E06-ownership/KEEL-135-reference-bindings-in-patterns.md)
- **S7.3 Self-host the back end**: [KEEL-139](E04-verification/KEEL-139-fast-proofs-of-large-structs.md), [KEEL-114](E10-self-hosting/KEEL-114-port-vc-gen-and-z3-ffi.md), [KEEL-115](E10-self-hosting/KEEL-115-port-c-backend-and-driver-reach-fixed-point.md), [KEEL-127](E08-stdlib/KEEL-127-std-io-in-keel.md), [KEEL-130](E08-stdlib/KEEL-130-std-process.md), [KEEL-131](E03-semantics/KEEL-131-function-types.md)
- **S7.4 Retire C++**: [KEEL-116](E10-self-hosting/KEEL-116-bootstrap-seed-and-c-retirement.md), [KEEL-117](E10-self-hosting/KEEL-117-prove-lexer-laws-in-keel.md), [KEEL-129](E03-semantics/KEEL-129-recursive-types-through-box-and-vec.md), [KEEL-133](E11-concurrency-kernel/KEEL-133-threads-and-a-clock-for-hosted-programs.md)

### W8: Concurrency and Kernel

- **S8.1 Effects**: [KEEL-120](E11-concurrency-kernel/KEEL-120-effect-annotations.md)
- **S8.2 Shared state**: [KEEL-121](E11-concurrency-kernel/KEEL-121-atomics.md), [KEEL-122](E11-concurrency-kernel/KEEL-122-spinlock-with-ghost-ownership-tokens.md)
- **S8.3 Interrupts**: [KEEL-123](E11-concurrency-kernel/KEEL-123-interrupt-rules.md)
- **S8.4 Microkernel**: [KEEL-124](E11-concurrency-kernel/KEEL-124-toy-microkernel.md)
