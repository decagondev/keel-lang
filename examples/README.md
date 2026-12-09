---
title: Examples
section: examples
summary: Runnable Keel programs, from hello world to a bootable kernel.
---

# Examples

| File | Shows | Available from |
|---|---|---|
| [hello.kl](hello.kl) | Smallest program | W1 |
| [add.kl](add.kl) | The first proof: a precondition rules out overflow | W1 |
| [basics.kl](basics.kl) | `requires`/`ensures`, expression bodies, chained comparisons | W1 |
| [overflow_bug.kl](overflow_bug.kl) | A failing proof with a counterexample | W1 |
| [sum.kl](sum.kl) | `for` loops with invariants, math in specs | W2 |
| [max_of.kl](max_of.kl) | Slices, `forall` and `exists` | W2 |
| [binary_search.kl](binary_search.kl) | `while`, `decreases`, `spec fn`, `Option` | W2/W3 |
| [ring.kl](ring.kl) | Structs, invariants, methods, `old`, test blocks | W3 |
| [door.kl](door.kl) | Enums, `match`, laws about a state machine | W3 |
| [bitmap_alloc.kl](bitmap_alloc.kl) | Frame allocator: no double alloc, no double free | W3/W4 |
| [stats/](stats/src/main.kl) | A package of three modules: `use`, `pub`, an opaque spec fn and a law across modules | W3 |
| [parse_u32.kl](parse_u32.kl) | `Result`, `?`, string specs | W6 |
| [uart.kl](uart.kl) | A 16550 UART driver over std.mmio's `Reg<T>`, booted on qemu (tests/boot) | W5 |
| [kernel/hello](kernel/hello/README.md) | Bootable kernel in QEMU | W5 |

Every example is checked in CI from its wave onwards (`tests/proofs/must_pass/` links here).
