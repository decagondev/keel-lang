---
title: keel-control(7)
section: manual
man: "7"
summary: if, match, while, for, loop, break, continue, return and the ? operator.
---

# keel-control(7)

## NAME

keel-control: control flow

**Available:** if/return W1, loops W2, match W3, ? W4, loop W5

## IF

```keel
let sign = if x < 0 { -1 } else if x == 0 { 0 } else { 1 }
```

`if` is an expression. Both branches must have the same type, unless one is `never`.

## MATCH

```keel
match cmd {
    Read(n) if n > 0 => read(n)
    Read(_) => Err(Empty)
    Write(b) => write(b)
}
```

Must be exhaustive. Arms are separated by newlines or commas. Guards use `if`.

<!-- test: check W3 -->
```keel
enum Cmd { Read(u32), Write(u8), Stop }

fn cost(c: Cmd) -> u32 = match c {
    Read(0) => 1
    Read(n) if n > 100 => 100
    Read(n) => n
    Write(_) => 0
    Stop => 0
}
```

The patterns, and what each matches:

| Pattern | Matches |
|---|---|
| `_` | anything |
| `x` | anything, binding it to `x` (unless `x` names a variant or a `const`: then that value) |
| `0`, `-1`, `b'a'`, `true`, `"s"` | that value |
| `0..10`, `b'a'..=b'z'` | an integer in the range (`..` excludes the end, `..=` includes it) |
| `Shape.Empty`, `Empty` | that variant without a payload |
| `Rect(w, h)`, `Some(x)` | that variant, with a pattern for each payload value |
| `Point { x, y: 0 }` | a struct, with patterns for the fields named (`x` alone binds `x`); fields not named match anything |

Their typing rules:

- **The subject** may be any type; a reference is matched as what it refers to.
- **Every pattern** must fit the subject's type: a literal of another type, a variant of another enum, or a struct pattern on a non-struct is `T0001`. A variant pattern takes one sub-pattern per payload value (`T0002`). A struct pattern's unknown field is `T0004`.
- **Bindings** have the type of the part they match, and are in scope in the guard and the body.
- **Arms** have one type, as the branches of an `if`: an arm of type `never` fits anything, and an arm made only of literals takes the others' type.
- **Exhaustive** (`T0005`): every value of the subject's type must be matched by an arm without a guard. Guarded arms do not count, because their guard may be false. The message names one value that no arm matches, such as `Rect(_, _)` or `Read(1..=4294967295)`. Integers are covered only by a `_`, a binding, or ranges and literals that together reach every value of the type.
- **Unreachable arms** (an arm after a `_` that matches everything) are `W0004`.

## WHILE

<!-- test: check W2 -->
```keel
fn contains(a: &[u32], key: u32) -> bool {
    var i: usize = 0
    while i < a.len
        invariant i <= a.len
        decreases a.len - i
    {
        if a[i] == key { return true }
        i += 1
    }
    false
}
```

Clauses go on their own lines after the condition, and the block then opens on its own line, the same shape as a function's contracts. Without clauses, write `while c {`.

- `invariant`: true before the first iteration and after every iteration. Several clauses are joined with `&&`.
- `decreases`: a non-negative quantity that shrinks every iteration. **Required** for `while`, unless the function returns `never` (or, from W5, is `@may_diverge`).

Only variables assigned inside the loop are forgotten between iterations. Everything else the prover knows before the loop stays known.

What keel-prove(1) proves for a loop, and the code when it fails:

| Where | Proven | Code |
|---|---|---|
| Before the first iteration | every invariant | V0005 |
| At the end of the body, and at each `continue` | every invariant again | V0006 |
| The same places | the measure was `>= 0` and is now smaller | V0007 |
| A `while` with no `decreases` | (nothing can be: the loop is reported) | V0007 |

Inside the body the prover knows the invariants and the condition. After the loop it knows the invariants and that the condition is false, or, after a `break`, what held at that `break`.

## FOR

```keel
for i in 0..n { total += a[i] }          // i = 0, 1, ..., n-1
for i in 0..=n { total += i }            // i = 0, 1, ..., n
```

`for` runs over a range (`a..b` or `a..=b`; anything else is `T0001`), and `i` has the range's type. The bounds are evaluated once, before the first iteration. `for` loops get their bounds (`0 <= i <= n`) and termination automatically. You add invariants only for facts specific to your loop. In an invariant, `i` is the index of the iteration about to run. When a loop over `a..b` ends, the prover knows `i` equals `b` (or `a`, if the range was empty). A loop over `a..=b` stops after the iteration with `i == b` without stepping past it, so `for i in 0u8..=255` runs 256 times and ends; it does not wrap. `continue` goes to the step, as the end of the body does.

## LOOP

`loop { }` runs forever. It is allowed only in functions returning `never` or marked `@may_diverge`. (Planned for W5 with kernel main loops; see Q-14 in the [Open Questions](../living/OPEN_QUESTIONS.md). It does not parse yet.)

## BREAK, CONTINUE, RETURN

As in C: `break` leaves the innermost loop, `continue` starts its next iteration. Neither takes a value or a label. `continue` must re-establish the loop invariant. `return` must establish the function's `ensures`.

## THE ? OPERATOR

```keel
let v = parse_u32(text)?
```

In a function returning `Result<U, E>`, `e?` on a `Result<T, E>` is the `v` of `Ok(v)`, or returns `Err(e)` from the function. In a function returning `Option<U>`, `e?` on an `Option<T>` is the `v` of `Some(v)`, or returns `None`. It is the same as:

```keel
let v = match parse_u32(text) {
    Ok(v) => v
    Err(e) => return Err(e)
}
```

So the early return must establish the function's `ensures`, as any `return` must, and the prover knows on the way on that `e` was `Ok(v)`.

- **The error type must be the same:** `?` on a `Result<T, E>` in a function returning `Result<U, F>` is `T0001` unless `E` is `F`. There is no conversion.
- **Option and Result do not mix:** `?` on an `Option` in a function returning a `Result`, or the other way round, is `T0001`. So is `?` in a function returning anything else, and `?` on anything else.
- **Not in a contract or a spec function**, which cannot return early: `T0001`.

## SEE ALSO

[keel-contracts(7)](keel-contracts.7.md), [keel-proving(7)](keel-proving.7.md)
