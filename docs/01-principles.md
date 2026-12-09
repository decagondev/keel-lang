---
title: Design Principles
section: design
summary: The opinionated rules every design and code decision is judged against.
---

# Design Principles

These principles settle arguments. When two good ideas conflict, the earlier principle wins.

## P1. Soundness over convenience
If the compiler says a law holds, it holds. Any feature that would make the prover lie (an unsound shortcut, an "assume" outside `trusted`, a solver `unknown` treated as success) is rejected, however convenient. **`unknown` is a failure.**

## P2. The manual comes first (UNIX)
Every feature is written as a man page *before* it is implemented. The manual is the spec, and the implementation follows it. A pull request that changes behaviour without changing `manual/` is incomplete. This is the Unix tradition of documenting the interface first and building to it.

## P3. Three lines beat ten
If three clear lines do the job, ten lines are a defect. This applies to the language, the standard library, the compiler source and the docs.

- One obvious way to do each thing.
- No boilerplate the compiler could infer: local types, frames (`&mut` *is* the frame), trivial `decreases` for `for` loops.
- No feature that only saves typing at the cost of readability (no macros, no implicit conversions, no operator overloading on non-numeric types).

```keel
// Good: the contract is the documentation
fn clamp(x: i32, lo: i32, hi: i32) -> i32
    requires lo <= hi
    ensures lo <= result <= hi
= if x < lo { lo } else if x > hi { hi } else { x }
```

## P4. Readable by humans, LLMs and scripts alike
- **Keywords are plain English words**: `requires`, `ensures`, `invariant`, `law`, `trusted`. No sigils carry meaning beyond `&`, `&mut`, `@attr`.
- **Braces, not significant indentation.** Indentation is fragile under copy-paste and LLM generation, while braces survive both.
- **Newlines end statements**, with one simple continuation rule (see `keel-lexical(7)`).
- **Every diagnostic has a stable code** (`V0003`) and a `--json` form, so tools never parse prose.
- **Canonical formatting** via `keel fmt`, with no options. Diffs stay small and code stays predictable for models.

## P5. Ownership is how we make proofs easy
We accept ownership's learning curve because it removes aliasing, and aliasing is what makes verification expensive. Keel goes further than Rust in simplicity: **references are second-class**. They can be parameters and locals but not struct fields, so Keel needs **no lifetime annotations**.

## P6. Proofs are the primary test
Example-based tests sample behaviour, while proofs cover all of it. Once a component's behaviour is captured by proven laws, those laws are its main tests. Smoke and regression tests stay forever as guardrails for what proofs cannot see: the spec itself, `trusted` code, the C compiler and the solver. See [Testing Strategy](04-testing-strategy.md).

## P7. Small trusted base, clearly marked
Everything not proven is visible: `trusted fn`, `trusted { }` blocks, `extern` functions, and the compiler's own trusted components (the solver, the C compiler, the code generator). `keel audit` lists all of it. The aim is less than 5% trusted lines in the std library and kernel.

## P8. Predictable proofs
Proofs that pass today and time out tomorrow destroy trust. We design for stability:

- Modular verification: callers see only callee contracts, never bodies.
- One SMT query per obligation, small contexts, explicit `reveal` for spec function bodies.
- Stability checks across solver seeds in CI (`--stability 5`).

## P9. Fail fast, explain well
Every error says **what** failed, **where**, **why**, and **one concrete next step**. Proof failures include a counterexample in source terms.

```text
error[V0003]: arithmetic overflow possible
  --> src/ring.kl:14:22
   |
14 |     r.buf[(r.head + r.len) % 64] = x
   |            ^^^^^^^^^^^^^^ u32 addition may exceed u32.MAX
   = counterexample: r.head = 4294967295, r.len = 1
   = help: add `invariant head < 64` to struct Ring, or use `+%` for wrapping
```

## P10. SOLID and modular, in the compiler and the language
The compiler is a set of small C++ libraries with one responsibility each, composed by the driver.

| SOLID | How Keel's compiler applies it |
|---|---|
| **S**ingle responsibility | One library per stage: `lex`, `parse`, `resolve`, `types`, `own`, `vc`, `smt`, `proof`, `cgen`, `driver`. |
| **O**pen/closed | New solvers via `ISolver`, new back ends via `IBackend`, new diagnostic renderers via `IDiagRenderer`, without editing existing stages. |
| **L**iskov substitution | Every `ISolver` passes the same conformance suite, and every back end passes the same codegen suite. |
| **I**nterface segregation | Narrow interfaces: `DiagSink::report`, `SourceMap::lookup`, `ISolver::check`. No god objects. |
| **D**ependency inversion | High-level stages depend on interfaces, and `driver/` is the only composition root that names concrete types. |

The language follows the same ideas: modules are files, `pub` is explicit, traits are small, and capabilities are passed in rather than reached for globally.

## P11. Boring technology in the toolchain
C++20, CMake, Z3, the system C compiler, doctest, RapidCheck, libFuzzer. Nothing exotic. Novelty goes into the language, not the build.

## P12. Living documents are part of the code
`living/DEVLOG.md`, `living/BUGS_AND_MITIGATIONS.md` and their siblings are updated in the same pull request as the change they describe. See [Living Documents](05-living-documents.md).
