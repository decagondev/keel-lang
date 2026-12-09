---
title: keel-intro(7)
section: manual
man: "7"
summary: Introduction to the Keel language, a proof-carrying systems language.
---

# keel-intro(7)

## NAME

keel-intro: what Keel is and how to read this manual

## DESCRIPTION

Keel is a systems programming language in which **the rules a program must obey are written next to the code and proven by the compiler**. The proofs are checked at compile time by an SMT solver, then erased. The output is plain, fast C with no run-time checks.

<!-- test: check W1 -->
```keel
fn add(a: u32, b: u32) -> u32
    requires a + b <= u32.MAX
    ensures result == a + b
= a + b
```

If this compiles, `add` never overflows and always returns the sum, **for every possible input**. No test could tell you that.

Keel guarantees, for all code outside `trusted` blocks:

- **No undefined behaviour**: no overflow, out-of-bounds access, division by zero, lossy cast, use-after-free or data race.
- **Every contract and law holds** for every input.
- **Every loop and recursive function terminates**, unless it is marked `@may_diverge` or returns `never`.

## THE MANUAL

The manual is the specification. It follows Unix man page conventions:

| Section | Contents |
|---|---|
| **1** | Commands: [keel(1)](keel.1.md), [keel-prove(1)](keel-prove.1.md), [keel-build(1)](keel-build.1.md), and the rest |
| **3** | Standard library: [std(3)](std.3.md) and one page per module |
| **5** | File formats: [keel.toml(5)](keel.toml.5.md), [keel-diagnostics(5)](keel-diagnostics.5.md) |
| **7** | Language and concepts: start with [keel-tour(7)](keel-tour.7.md) |

## READING ORDER

1. [keel-tour(7)](keel-tour.7.md): a 20-minute tutorial.
2. [keel-contracts(7)](keel-contracts.7.md): `requires`, `ensures`, `invariant`, `decreases`.
3. [keel-ownership(7)](keel-ownership.7.md): moves and borrows.
4. [keel-spec(7)](keel-spec.7.md): spec functions, laws and lemmas.
5. [keel-proving(7)](keel-proving.7.md): what to do when a proof fails.

Reference pages: [keel-lexical(7)](keel-lexical.7.md), [keel-syntax(7)](keel-syntax.7.md), [keel-types(7)](keel-types.7.md), [keel-arith(7)](keel-arith.7.md), [keel-functions(7)](keel-functions.7.md), [keel-control(7)](keel-control.7.md), [keel-modules(7)](keel-modules.7.md), [keel-generics(7)](keel-generics.7.md), [keel-trusted(7)](keel-trusted.7.md), [keel-layout(7)](keel-layout.7.md), [keel-errors(7)](keel-errors.7.md), [keel-style(7)](keel-style.7.md), [keel-agents(7)](keel-agents.7.md), [keel-examples(7)](keel-examples.7.md).

## STABILITY

Pages carry an **Available** line naming the wave that implements them. A feature documented for a later wave is the agreed design but is not implemented yet.

## SEE ALSO

[keel(1)](keel.1.md), [keel-tour(7)](keel-tour.7.md)
