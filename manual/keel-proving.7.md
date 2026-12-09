---
title: keel-proving(7)
section: manual
man: "7"
summary: How proofs work, how to read a failure, and a checklist for fixing one.
---

# keel-proving(7)

## NAME

keel-proving: working with the prover

**Available:** W1 onwards

## HOW IT WORKS

For each function, the compiler builds **obligations**: one per possible overflow, out-of-bounds index, callee precondition, postcondition, invariant and so on. Each obligation is a formula sent to the Z3 SMT solver, which answers one of:

| Answer | Meaning | Result |
|---|---|---|
| proven | true for all inputs | ✓ |
| counterexample | here is an input where it is false | error with values |
| unknown / timeout | the solver gave up | error **V0011** (never silently accepted) |

Verification is modular: each function is proven using only the *contracts* of the functions it calls.

**What the prover handles, by wave.** W1: straight-line code and `if`, calls, `spec fn` calls, lemmas, `assert` and every machine operation (overflow, division, casts, shifts). W2: loops (`while`, `for`), arrays and slices (index bounds), quantifiers. W3: structs, enums and `match`, struct invariants and refinement types, writes through a `&mut` parameter, laws. W4: writes through references that borrow (`let r = &mut x`), generic code (proven for each type it is used at, keel-generics(7)), traits' laws (proven for each impl, and then facts generic code relies on, keel-generics(7) TRAITS) and `?` (keel-control(7)). A construct the prover cannot handle yet is **never skipped**: its function gets a V0011 that names it and the wave that brings it, so `keel prove` cannot report a proof it did not do.

**Functions from other modules** (`std.io.println`, until modules arrive in KEEL-025) have no contract the prover can see yet. A call to one has no precondition to prove, and its result is any value of its return type.

## READING A FAILURE

```text
error[V0006]: loop invariant may not be preserved
  --> max.kl:10:19
   |
 9 |     for i in 1..a.len
   |     ----------------- this loop (continues to line 13)
10 |         invariant forall j in 0..i: best >= a[j]
   |                   ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ may be false after an iteration
   = counterexample: a = [0, 0, 1], best = 0, i = 3
   = help: strengthen the invariant with the facts the body relies on
```

(This is `max_of` with its `best = a[i]` forgotten: after the iteration for `i = 2`, `best` is still `0` but `a[2]` is `1`. Arrays show their length and first elements; a longer one ends in `...`. The test `tests/proofs/array-counterexample.ktest` pins this output.)

The counterexample is a state the prover thinks is possible. Ask: **can this really happen?**

- **Yes**: you found a bug in the code. Fix it.
- **No**: the prover is missing a fact. Give it the fact (see the checklist below).

## CHECKLIST WHEN A PROOF FAILS

1. **Is the code wrong?** Run the counterexample in your head.
2. **Is a precondition missing?** Callers might really pass those values.
3. **Is a loop invariant missing?** Inside a loop, the prover knows *only* the invariant about variables the loop changes. State everything you rely on: bounds, relationships, "unchanged" facts.
4. **Is a callee's `ensures` too weak?** The prover cannot see the callee's body.
5. **Is a spec function opaque, or unfolded too little?** A call unfolds one level (keel-spec(7)). A proof that needs several steps at once (`tri(3) == 6`) says `reveal tri with fuel 4` in a `by` block or in ghost code. A spec function of another module needs `reveal f`.
6. **Is a quantifier not firing?** Add an `assert` of the specific instance you need: `assert a[k] <= key` (see QUANTIFIERS).
7. **Is a lemma needed?** Prove a helper fact once with a `lemma` and call it.
8. **Is it bit-twiddling?** Add `@bitvector` (see BIT-VECTOR PROOFS).
9. **Is it a timeout (V0011)?** Split the function, add intermediate `assert`s, or raise `@timeout`. Look for a product of two variables first (see STYLE THAT PROVES WELL).

## TOOLS

| Command | Use |
|---|---|
| `keel prove --explain fn` | List every obligation in `fn`, with its status, its goal and what was known there |
| `keel prove --timings` | Find slow obligations, and how much the cache answered |
| `keel prove --smt-out dir/` | Write each query as an `.smt2` file that `z3` (or any SMT-LIB solver) replays |
| `keel prove --stability 5` | Detect proofs that pass only by luck (W6) |

**Reading `--explain`.** When an obligation fails, look at its "knowing" list. Is the fact you expected the prover to have there? If not, it was never stated: in a loop, an invariant is missing; after a call, the callee's `ensures` does not say it. If it is there and the goal still fails, the counterexample shows why. For a slow obligation (`--timings`), "knowing" also shows what the solver is juggling. A product of two variables is the first thing to look for (STYLE THAT PROVES WELL).

## QUANTIFIERS

A `forall` fact is not used everywhere at once. The solver instantiates it when a term in the proof matches its **trigger**. `forall i in 0..a.len: a[i] > 0` has the trigger `a[i]`, so the fact is used for each `a[k]` the proof mentions, and for no other `k`.

- **When a quantified fact seems ignored,** the proof never mentions the instance you need. Mention it: `assert a[k] > 0`, or use `a[k]` in the code.
- **An `exists` you need to prove** needs a witness the solver can see. If `best == a[j]` holds for the `j` you just read, write the invariant so that the witness is an array read in the proof, or `assert best == a[j]` right after.
- **`@trigger(e)`** picks the pattern yourself, when the automatic one is too narrow (never fires) or too broad (fires on everything and slows the proof): `forall i in 0..n @trigger(f(i)): f(i) <= g(i)`. Every bound variable must appear in `e`.
- **State order facts pairwise.** "Sorted" written as `forall i in 1..a.len: a[i - 1] <= a[i]` implies `a[i] <= a[j]` for `i < j` only by induction, which the solver does not do: a binary search over it times out (V0011). Write `forall i in 0..a.len: forall j in i..a.len: a[i] <= a[j]` instead, or prove the pairwise form once with a lemma.
- **Out of bounds in specs** is not an error, but nothing is known there: guard your quantifiers with the range (`0..a.len`), not with an implication you might forget.
- **Equal values are one value.** Where a proof compares two `seq`s or two `map`s with `==` (in a contract, an `assert` or a lemma's `requires`), the two are one value from there on, so what is said of one is said of the other: from `a == b`, `f(a) == f(b)` for any spec function `f` (KEEL-128). Only compared pairs are: to carry `f(s[i..j])` over to an equal `t`, `assert s[i..j] == t` first. Nothing is known of a `seq` outside `0..len`, or of a `map` off its keys, so two equal values cannot be told apart there either.
- **Built values inside a quantifier** (`s[i..j]`, `s.push(x)`, `s + t`, with `i` bound) mean what they mean outside one: their facts hold for every value of the bound variables, used where the proof mentions the term (KEEL-128). So `forall i in 0..n: text(b + t, i) == text(b, i)` can be proven at once, not one `i` at a time.
- **A call's contract that mentions another call** (`ensures result.is_ok() ==> ...`) needs that call to be known too: call it in the code after the first, `let _ = r.is_ok()`, so its `ensures` joins the proof (BUG-0074, open).

## STYLE THAT PROVES WELL

- Small functions with precise contracts.
- `for` instead of `while` where possible (free bounds and termination).
- Struct invariants for facts that always hold, so they are not repeated in every contract.
- Laws for the important rules. Lemmas for reusable steps.
- **Keep arithmetic linear where you can.** `i * 10` and `n + i` are linear; `i * n` (two variables multiplied) is not, and nonlinear integer arithmetic is where the solver is slowest and least stable: a proof can pass, then time out on a busy machine (V0011). Prefer a constant factor, a running sum (`acc += n` each iteration instead of `i * n`), or a lemma that proves the product fact once.

## BIT-VECTOR PROOFS

**Available:** W5 (KEEL-088)

By default the prover knows almost nothing about `&`, `|`, `^`, `!`, `<<` and `>>`: only that the result is a value of its type (keel-arith(7) BITWISE OPERATIONS). A function that needs their exact meaning adds `@bitvector`:

<!-- test: check W5 -->
```keel
/// Is `x` a multiple of `a`, a power of two?
@bitvector
fn is_aligned(x: u64, a: u64) -> bool
    requires a != 0 && a & (a - 1) == 0
    ensures result == (x & (a - 1) == 0)
= x & (a - 1) == 0

/// `x` rounded up to a multiple of `a`, a power of two.
@bitvector
fn align_up(x: u64, a: u64) -> u64
    requires a != 0 && a & (a - 1) == 0
    requires x + (a - 1) <= u64.MAX
    ensures result & (a - 1) == 0 && result >= x && result - x < a
= (x + (a - 1)) & !(a - 1)

/// How many of the low four bits of `n` are set.
spec fn ones4(n: u32) -> int = (n & 1) + ((n >> 1) & 1) + ((n >> 2) & 1) + ((n >> 3) & 1)

/// How many bits of `x` are set, nibble by nibble.
spec fn ones32(x: u32) -> int =
    ones4(x & 0xF) + ones4((x >> 4) & 0xF) + ones4((x >> 8) & 0xF) + ones4(
    (x >> 12) & 0xF
) + ones4((x >> 16) & 0xF) + ones4((x >> 20) & 0xF) + ones4((x >> 24) & 0xF) + ones4(x >> 28)

/// The number of set bits, by the SWAR method: pairs, then nibbles, then bytes summed by a multiply.
@bitvector
fn popcount(x: u32) -> u32
    ensures result == ones32(x)
{
    let a = x -% ((x >> 1) & 0x5555_5555)
    let b = (a & 0x3333_3333) +% ((a >> 2) & 0x3333_3333)
    let c = (b +% (b >> 4)) & 0x0F0F_0F0F
    (c *% 0x0101_0101) >> 24
}
```

In a `@bitvector` function every fixed-width integer is a **bit-vector** of its width, and every operator has its exact machine meaning, which the solver decides by reducing it to bits. The rest of the language is unchanged:
- **Contracts still use mathematical arithmetic** (keel-arith(7) TWO WORLDS). In `requires x + (a - 1) <= u64.MAX` the sum cannot overflow.
- **Each `int` is a wider bit-vector,** wide enough for every value it can take. That width is worked out from the integer types and literals it is made of, through `+`, `-`, `*`, `/`, `%`, the bit operators and comparisons. So an `int` in a `@bitvector` function must be built from fixed-width values and literals.
- **The obligations are the same:** overflow (V0003), division (V0009), casts (V0010) and shift amounts (V0015).
- **Callers see the contract as always.** They do not prove in bit-vectors, so outside `@bitvector` a bit operator in the contract is still only a value of its type. A caller that must prove a `requires` like `a & (a - 1) == 0` is itself `@bitvector`; one that only uses `popcount`'s `ensures` need not be.

**What a `@bitvector` function may hold:** integers, `bool`, and `int` values built as above. Its parameters and result have integer or `bool` types (`T0001` otherwise), and so must everything it computes (`V0011` otherwise). It may call:
- other functions, whose contracts it then reads in bit-vectors;
- spec functions that are not recursive and take and return integers or `bool`, which it expands in place.

Anything it cannot state in bit-vectors is `V0011`, with the reason, and never skipped:
- a quantifier, an array or slice, a struct or enum, a string, a `seq`, `set` or `map`;
- an `int` with no bound from its types and literals, or wider than 127 bits (a product of two `u64`s is);
- a spec function that is recursive or not visible here;
- a call whose contract needs one of these.

**Cost.** Reducing to bits is exact but expensive for wide multiplication, division and `%`. Prefer masks to `%` where a power of two is involved, as `is_aligned` does, and split 64-bit work into 32-bit functions where it is heavy.
- `@bitvector` goes on a `fn` or a `lemma`, not on a `spec fn`, and takes no arguments (`T0001`).
- A `spec fn` is expanded where a `@bitvector` function uses it.

## STRINGS

A `str` is proven as its bytes, with one fact more: every `str` is valid UTF-8 (std.str(3) WHAT THE PROVER KNOWS). So:

- **Indexing** gives bytes. `s[i]` is a `u8`, and `s.len` counts bytes, not characters.
- **Slicing proves boundaries.** `s[i..j]` needs `i` and `j` at character boundaries (V0016). After `str.find(s, b)` for an ASCII `b`, the position is one. Stepping by `str.char_len` keeps `i` on one, with the invariant `str.is_boundary(s, i)`.
- **Parsing has a specification.** `str.decimal_value` and `str.decimal_prefix` say what a number's digits denote. A loop that reads digits keeps `v == decimal_prefix(s, i)`, as std.str's `parse_u32` does.

## SEE ALSO

[std.str(3)](std.str.3.md), [keel-contracts(7)](keel-contracts.7.md), [keel-prove(1)](keel-prove.1.md), [keel-errors(7)](keel-errors.7.md), [keel-arith(7)](keel-arith.7.md)
