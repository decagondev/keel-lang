---
title: keel-arith(7)
section: manual
man: "7"
summary: Integer semantics, including proven overflow freedom, wrapping operators, casts and math in specs.
---

# keel-arith(7)

## NAME

keel-arith: how integer arithmetic works

**Available:** W1

## TWO WORLDS

The meaning of `+` depends on **where it is written**:

| Where | Meaning |
|---|---|
| Executable code (function bodies) | **Machine arithmetic.** The result must fit the type, and the compiler must prove it. |
| Contracts, `spec fn`, `law`, `ghost` code | **Mathematical arithmetic.** Unbounded integers. Nothing overflows. |

Precisely, mathematical arithmetic applies in `requires`, `ensures`, `decreases`, loop `invariant` and `decreases`, `assert`, a struct's `invariant`, a type alias's `where`, a `spec fn` or `lemma`, a `law` and its `by` proof, and the initializer of a `ghost let`. Everywhere else in a function body it is machine arithmetic. These places are the *spec* and *ghost* modes of keel-contracts(7) MODES.

There, integers of any types mix, and arithmetic gives an `int`, an unbounded integer. `nat` is an `int` that is at least 0. Both are spec-only types (`T0012` in compiled code).

<!-- test: check W1 -->
```keel
fn add(a: u32, b: u32) -> u32
    requires a + b <= u32.MAX // mathematical: the true sum
    ensures result == a + b // mathematical
= a + b // machine: proven not to overflow
```

## PROOF OBLIGATIONS

| Operation | Obligation | Code |
|---|---|---|
| `a + b`, `a - b`, `a * b`, unary `-a` | result fits in the type | V0003 |
| `a / b`, `a % b` | `b != 0`, and not `T.MIN / -1` for signed types | V0009 |
| `x as T` | value fits in `T` | V0010 |
| `a << n`, `a >> n` | `n < bit width` | V0015 |

Nothing is checked at run time. If a property cannot be proven, the program does not compile.

## WRAPPING ARITHMETIC

When you *want* modular arithmetic (hashes, checksums, ring counters), say so:

```keel
let h = h *% 31 +% (c as u32)      // wraps modulo 2^32
```

`+% -% *%` never produce obligations. For saturating, checked or overflowing variants, see [std.num(3)](std.num.3.md).

The result is the mathematical result modulo `2^n` for an `n`-bit type, read back in the type's range: `255u8 +% 1` is `0`, and `127i8 +% 1` is `-128` (two's complement). The prover knows these values exactly, so a contract may say what a wrapping operation gives.

In contracts and ghost code too, a wrapping operator is **not** mathematical: it keeps its operands' type and wraps at its width, so `w +% 10 == 4` holds for a `u8` `w` of 250 wherever it is written. Both sides must be the same machine integer type (a literal takes the other side's). On `int` or `nat`, which have no width, and on two different types, it is T0001: convert with `as` first, `(x as u32) +% 1`.

## CASTS

`as` converts between integer types and is **always value-preserving**. Widening (`u8 as u32`) is trivially proven. Narrowing (`u32 as u8`) requires a proof that the value fits. To deliberately truncate, use `num.trunc` (std.num(3)): `let low: u8 = num.trunc(x)`.

## DIVISION

Division truncates toward zero. `%` has the sign of the dividend, as in C: `-7 / 2` is `-3` and `-7 % 2` is `-1`. The prover uses exactly this meaning. In specifications a division by zero is not an error, and its value is unspecified: a contract that divides should say why the divisor is not zero.

## BITWISE OPERATIONS

`& | ^ << >>` work on unsigned and signed types. Proofs about them use a fast approximate model by default: the prover knows only that the result is a value of the type (and, for a shift, proves the amount is below the bit width, V0015). Functions that need exact bit-level reasoning add `@bitvector` (W5, keel-proving(7) BIT-VECTOR PROOFS).

## SEE ALSO

[keel-contracts(7)](keel-contracts.7.md), [std.num(3)](std.num.3.md)
