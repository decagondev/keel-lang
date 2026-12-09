---
title: std.num(3)
section: manual
man: "3"
summary: Checked, saturating and truncating integer operations, powers of two and bit counts.
---

# std.num(3)

## NAME

std.num: checked, saturating and truncating integer operations, powers of two and bit counts

**Available:** W4

## SYNOPSIS

```keel
use std.num
```

## DESCRIPTION

The alternatives to proving that ordinary arithmetic cannot overflow. Each function is generic over every integer type (`T: Int`, keel-generics(7) BOUNDS), written in Keel and proven for each type it is used at: nothing is trusted. Their contracts say exactly what they give, in mathematical integers, so callers can reason about the result. Wrapping arithmetic is the operators `+% -% *%` (keel-arith(7)).

## API

### `checked_add`

```keel
pub fn checked_add<T: Int>(a: T, b: T) -> Option<T>
    ensures result == (if T.MIN <= a + b && a + b <= T.MAX { Some(a + b) } else { None })
```

Also `checked_sub` (`a - b`) and `checked_mul` (`a * b`), with the same contract.

### `checked_div`

```keel
pub fn checked_div<T: Int>(a: T, b: T) -> Option<T>
    ensures result == (if b == 0 || a / b > T.MAX { None } else { Some(a / b) })
```

`None` when dividing by zero, or `T.MIN / -1`.

### `saturating_add`

```keel
pub fn saturating_add<T: Int>(a: T, b: T) -> T
    ensures result == (if a + b > T.MAX { T.MAX } else if a + b < T.MIN { T.MIN } else { a + b })
```

Also `saturating_sub` and `saturating_mul`.

### `trunc`

```keel
pub fn trunc<T: Int, U: Int>(x: U) -> T
    ensures (result - x) % (T.MAX - T.MIN + 1) == 0
```

`x` modulo `2^bits` of `T`, read in `T` (two's complement): `num.trunc::<u8, u32>(300)` is `44`, and `num.trunc::<i8, u32>(200)` is `-56`. It is the deliberate narrowing that `as` refuses (keel-arith(7) CASTS). `T` usually comes from what is expected: `let low: u8 = num.trunc(x)`.

### `pow2`

```keel
pub fn pow2(n: u32) -> u64
    requires n < 64
    ensures result == two_to(n)
```

### `is_pow2`

```keel
pub fn is_pow2(x: u64) -> bool
    ensures result == power_of_two(x)
```

### `align_up`

```keel
pub fn align_up(x: usize, a: usize) -> usize
    requires a > 0 && x + a - 1 <= usize.MAX
    ensures result >= x && result % a == 0 && result - x < a
```

The first multiple of `a` at or after `x`: for any `a > 0`, usually a power of two. Common in allocators.

### `leading_zeros`

```keel
pub fn leading_zeros<T: Int>(x: T) -> u32
    ensures result == bit_len(T.MAX - T.MIN) - bit_len(pattern(x))
```

`bit_len(T.MAX - T.MIN)` is the width of `T` in bits. Also `trailing_zeros` (`trailing(pattern(x))`, and the width for 0) and `count_ones` (`ones(pattern(x))`), each also `ensures result <= bit_len(T.MAX - T.MIN)`: at most the width. Each is proven by halving, in arithmetic. For bit tricks proven in bit-vectors, see keel-proving(7) BIT-VECTOR PROOFS.

### The model

```keel
pub spec fn pattern<T: Int>(x: T) -> int   // the bits of x as a number: x when x >= 0,
                                           // x + 2^bits of T when not (two's complement)
pub spec fn two_to(n: int) -> int          // 2^n, for n >= 0
pub spec fn power_of_two(x: int) -> bool   // x is 2^n for some n >= 0
pub spec fn bit_len(x: int) -> int         // the number of bits of x >= 0: 0 for 0
pub spec fn trailing(x: int) -> int        // the zero bits below the lowest one of x > 0
pub spec fn ones(x: int) -> int            // the one bits of x >= 0
pub spec fn rem(x: int, n: int) -> int     // x % n
```

`rem` (KEEL-095) is `%` under a name. Outside std.num a proof sees only the name, as of every spec function of another module (keel-spec(7)), so a proof that carries remainders around without needing their values stays linear: std.map(3)'s homes are `num.rem(k.hash(), n)`. Where the value matters, `reveal num.rem`.

## EXAMPLES

<!-- test: check W4 -->
```keel
use std.num

fn average(a: u32, b: u32) -> u32 = match num.checked_add(a, b) {
    Some(s) => s / 2
    None => a / 2 + b / 2
}
```

## SEE ALSO

[keel-arith(7)](keel-arith.7.md), [std.mem(3)](std.mem.3.md)
