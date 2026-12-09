---
title: The Keel Manual
section: manual
summary: Man-page style reference for the Keel language, toolchain and standard library.
---

# The Keel Manual

The manual is the **specification** (ADR-0009). Features are documented here before they are implemented, and implementations follow the manual. Examples in these pages are extracted and run in CI.

**New here?** Read [keel-intro(7)](keel-intro.7.md), then [keel-tour(7)](keel-tour.7.md).

## Section 7: Language and concepts

| Page | Description |
|---|---|
| [keel-intro(7)](keel-intro.7.md) | Introduction to the Keel language, a proof-carrying systems language. |
| [keel-tour(7)](keel-tour.7.md) | A 20-minute tutorial covering programs, contracts, proofs, loops, data, laws and ownership. |
| [keel-lexical(7)](keel-lexical.7.md) | Lexical structure covering characters, comments, identifiers, literals and the newline rule. |
| [keel-syntax(7)](keel-syntax.7.md) | The complete Keel grammar in EBNF, plus operator precedence. |
| [keel-types(7)](keel-types.7.md) | Primitive types, arrays and slices, structs, enums, refinement types and spec-only types. |
| [keel-arith(7)](keel-arith.7.md) | Integer semantics, including proven overflow freedom, wrapping operators, casts and math in specs. |
| [keel-functions(7)](keel-functions.7.md) | Declaring functions and methods, expression bodies, main, and function modes. |
| [keel-control(7)](keel-control.7.md) | if, match, while, for, loop, break, continue, return and the ? operator. |
| [keel-contracts(7)](keel-contracts.7.md) | requires, ensures, invariant, decreases, old, result, assert and quantifiers. |
| [keel-spec(7)](keel-spec.7.md) | spec functions, laws, lemmas, ghost code, reveal and fuel. |
| [keel-ownership(7)](keel-ownership.7.md) | Moves, borrows, second-class references, drop and allocation. |
| [keel-modules(7)](keel-modules.7.md) | Files are modules. Covers use, pub, packages and the prelude. |
| [keel-generics(7)](keel-generics.7.md) | Generic functions and types, and traits with laws. |
| [keel-trusted(7)](keel-trusted.7.md) | The trust boundary covering trusted functions and blocks, raw pointers, assume, extern C and inline asm. |
| [keel-layout(7)](keel-layout.7.md) | Attributes that control memory layout, linkage and placement. |
| [keel-effects(7)](keel-effects.7.md) | Planned design for effect annotations and interrupt rules (wave 8). |
| [keel-proving(7)](keel-proving.7.md) | How proofs work, how to read a failure, and a checklist for fixing one. |
| [keel-errors(7)](keel-errors.7.md) | Every diagnostic code with what it means and how to fix it. |
| [keel-style(7)](keel-style.7.md) | The house style. Three lines beat ten, contracts are documentation, and keel fmt decides layout. |
| [keel-agents(7)](keel-agents.7.md) | A compact guide for AI agents writing Keel code and proofs. Printed by keel guide. |
| [keel-examples(7)](keel-examples.7.md) | Annotated example programs, from hello world to a bootable kernel. |

## Section 1: Commands

| Page | Description |
|---|---|
| [keel(1)](keel.1.md) | The Keel toolchain driver. |
| [keel-audit(1)](keel-audit.1.md) | List everything that is assumed rather than proven. |
| [keel-build(1)](keel-build.1.md) | Prove and compile to a native binary. |
| [keel-check(1)](keel-check.1.md) | Run the front end without proving. |
| [keel-doc(1)](keel-doc.1.md) | Generate HTML API documentation. |
| [keel-explain(1)](keel-explain.1.md) | Explain a diagnostic code. |
| [keel-fmt(1)](keel-fmt.1.md) | Format Keel source canonically. |
| [keel-lsp(1)](keel-lsp.1.md) | Run the language server. |
| [keel-new(1)](keel-new.1.md) | Create a new Keel package. |
| [keel-prove(1)](keel-prove.1.md) | Prove every obligation in a package or file. |
| [keel-run(1)](keel-run.1.md) | Build and run a program. |
| [keel-test(1)](keel-test.1.md) | Prove the package, then run its test blocks. |
| [ktest(1)](ktest.1.md) | The repository's regression and smoke test runner, driven by directives in test files. |

## Section 3: Standard library

| Page | Description |
|---|---|
| [std(3)](std.3.md) | The Keel standard library. |
| [std.alloc(3)](std.alloc.3.md) | Allocator capability and basic allocators. |
| [std.box(3)](std.box.3.md) | A single owned heap value. |
| [std.core(3)](std.core.3.md) | Primitive constants, Ordering and the core traits. |
| [std.io(3)](std.io.3.md) | Console input and output for hosted programs. |
| [std.map(3)](std.map.3.md) | A verified hash map. |
| [std.mem(3)](std.mem.3.md) | Moving values around safely. |
| [std.mmio(3)](std.mmio.3.md) | Memory-mapped device registers. |
| [std.num(3)](std.num.3.md) | Checked, wrapping, saturating and truncating integer operations. |
| [std.option(3)](std.option.3.md) | Optional values. |
| [std.result(3)](std.result.3.md) | Results of operations that can fail. |
| [std.slice(3)](std.slice.3.md) | Verified algorithms on slices. |
| [std.spec(3)](std.spec.3.md) | Mathematical sequences, sets, maps and lemmas for proofs. |
| [std.str(3)](std.str.3.md) | UTF-8 text views and proven parsing. |
| [std.sync(3)](std.sync.3.md) | Atomics and spin locks (planned). |
| [std.vec(3)](std.vec.3.md) | Growable arrays, specified as mathematical sequences. |

## Section 5: File formats

| Page | Description |
|---|---|
| [keel-diagnostics(5)](keel-diagnostics.5.md) | The machine-readable diagnostic format. |
| [keel.toml(5)](keel.toml.5.md) | The package manifest format. |
