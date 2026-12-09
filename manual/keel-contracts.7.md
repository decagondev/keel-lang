---
title: keel-contracts(7)
section: manual
man: "7"
summary: requires, ensures, invariant, decreases, old, result, assert and quantifiers.
---

# keel-contracts(7)

## NAME

keel-contracts: stating what code must do, and having it proven

**Available:** requires/ensures W1, loops and quantifiers W2, structs, enums, struct invariants and refinements W3

## SYNOPSIS

```keel
fn f(params) -> T
    requires P          // caller must prove P
    ensures Q           // f must prove Q (may use `result` and `old(e)`)
    decreases M         // for recursive f
{ ... }
```

## DESCRIPTION

A **contract** is a promise between a function and its callers. The caller proves `requires`, and the function proves `ensures`. Verification is **modular**: when checking a call, the compiler looks only at the callee's contract, never at its body. So changing a body can break only that function's proof, and changing a contract can break only its callers.

Several clauses of the same kind are joined with `&&`. Contract expressions use **mathematical** arithmetic ([keel-arith(7)](keel-arith.7.md)).

## CLAUSES

| Clause | Where | Meaning |
|---|---|---|
| `requires P` | fn | Precondition. Assumed inside, proven at each call (V0001). |
| `ensures Q` | fn | Postcondition. Proven at each return (V0002). |
| `decreases M` | fn, while | Termination measure (V0007). |
| `invariant I` | while, for, struct | Loop or data invariant (V0005, V0006, V0012). |
| `assert P` | statement | Proven at that point (V0008). **Not** a run-time check. |

## SPECIAL EXPRESSIONS

| Expression | Valid in | Meaning |
|---|---|---|
| `result` | `ensures` | The return value |
| `old(e)` | `ensures`, `invariant` | Value of `e` at function entry |
| `a ==> b` | specs | Implication: if `a` then `b` |
| `a <==> b` | specs | Equivalence |
| `forall i in r: P` | specs | `P` holds for every `i` in range `r` |
| `exists i in r: P` | specs | `P` holds for some `i` in range `r` |
| `forall (x: T, ...): P` | specs | Unbounded quantifier over a type |
| `lo <= x < hi` | anywhere | Chained comparison |

## VERIFICATION

How keel-prove(1) uses the clauses, one function at a time:

- **At entry** every `requires` is assumed, and so is the range of every parameter's type (a `u8` is between 0 and 255).
- **Along the body** each `assert P` is proven where it stands (V0008), then assumed. Each operation's safety obligation (keel-arith(7)) is proven, then assumed. An `if` splits the proof into its two paths and joins them after.
- **At each return**, the explicit `return e` and the value at the end of the body alike, **each `ensures` clause is proven separately** (V0002), with `result` the returned value. A failing clause is reported at the clause, with the return it fails on as a label. A function with no `ensures` proves only its safety.
- **At each call** of a function `g`, each `requires` of `g` is proven with the arguments in place of its parameters (V0001). After the call, the prover knows the range of `g`'s return type and every `ensures` of `g`, and nothing else: never `g`'s body.
- **A `spec fn` call** is a value of that function, and means its body at those arguments: the prover unfolds it one level, where its `requires` hold, and the calls inside the body are values of the function again (keel-spec(7) fuel). Every call site talks about the same function, so `f(i)` in an invariant and `f(i + 1)` in the next iteration meet. So does a call in a contract, a law or ghost code of a pure function with an `=` body of the same module (keel-functions(7)).
- **A law** is proven like a function with no `requires` whose parameters range over their types: its `by` block runs first, then its rule is proven (V0013).
- **A lemma called as a statement** is a call: its `requires` is proven there, and its `ensures` is known afterwards. Each lemma is proven once, as a function whose `ensures` must follow from its `requires` and its ghost body.
- **Indexing** `a[i]` in compiled code is proven in bounds, `i < a.len` (V0004). A slicing `a[lo..hi]` is proven `lo <= hi <= a.len` (`hi < a.len` for `lo..=hi`). In specs an index makes no obligation: `a[i]` with `i` out of bounds is some value of the element type, about which nothing is known, so a spec should guard it (`forall i in 0..a.len: ...`).
- **Arrays are values.** `b = a` copies, and `a[i] = v` changes `a` and nothing else: after it, `a[i] == v`, every other element is as before, and `a.len` is unchanged. A `&[T]` or `&T` argument is read through, so a callee's `requires` and `ensures` can talk about `a[i]` and `a.len`.
- **`&mut` arguments.** After a call that takes `&mut x`, `x` is what the callee's `ensures` say `*p` is, with `old(*p)` its value before the call. Nothing else about it is known (`&mut a[i]` forgets all of `a`). A reference variable passed as `&mut` (`bump(r)`) comes back the same way, and so does what it borrows.
- **A `&mut` inside an argument** (`set(Some(&mut v))`, an `Option<&mut T>` variable) may be written by the callee, which no `ensures` can describe: after the call, every variable it may point into is unknown, apart from its type. Everything no `&mut` reaches keeps what was known.
- **Writing through a `&mut` parameter** (`p.len += 1`, `p.buf[i] = v`, `*p = v`, from W3) changes what the parameter points at, and the caller sees the final value. In `ensures`, `p.len` is the value at return and `old(p.len)` the value at entry.
- **Writing through a reference variable** (from W4). After `let r = &mut x` (or `&mut x.f`, or `&mut a[i]`), `*r = v` writes `x` (or `x.f`, or `a[i]` with `i` as it was at the borrow), exactly as if it were written directly; reading `*r` reads it. When the prover cannot name what `r` borrows (it came from a call, from a `match` payload, or from different places on different branches), a write through `r` makes every variable `r` may point into unknown instead. A `&mut` bound from a parameter's payload points into the caller's memory: writing through it changes nothing the function can see except `*r`.
- **Loops** forget what they may change: every variable assigned in the body, every place the body takes or passes `&mut` of, and what the references it writes through borrow.
- **Structs are values** (from W3). `p.x` is field `x` of `p`. `p.x = v` gives `p` a new value whose `x` is `v` and whose other fields are as before. `a == b` on two structs (in a contract) means every field is equal.
- **Enums are values.** A variant built (`Some(x)`) is that variant with that payload. `a == b` on two enums means the same variant with equal payloads. A `match` is proven arm by arm: each arm knows its pattern matched, that no earlier arm did, and its guard. The prover relies on exhaustiveness, which the type checker proved (T0005).
- **Struct invariants** (V0012). A struct's `invariant` is proven when a value is built (`Range { lo: 1, hi: 0 }`), when one is passed to a function or returned, and after a field of one is assigned (`r.lo = 5`). It is assumed for every value that comes from somewhere it was already proven: a parameter at entry, a call's result, a `&mut` argument after the call, and a field read. Inside a method on the struct that takes `&mut self`, assigning `self`'s fields does not prove the invariant; it must hold again at each return (V0012 there).
- **Refinement types** (V0012). For `type Port = u16 where self >= 1024`, the `where` is proven for a value flowing into a `Port`: an argument, a returned value, a `let p: Port = e`, an assignment to a `Port` variable, and a field of type `Port` when it is built or assigned. It is assumed for a value read from one: a parameter at entry, a call's result, a field read. A refinement inside another type (`[Port; 4]`, `Option<Port>`) is V0011 until W4.
- **Quantifiers.** `forall i in lo..hi: P` means: for every `i` with `lo <= i < hi`, `P` (`lo <= i <= hi` for `..=`). `exists i in lo..hi: P` means: for some such `i`. A typed binder (`forall (x: u32): P`) ranges over its type's values. The solver uses a quantified fact only when it sees a term that matches its **trigger**, a pattern chosen automatically from the array reads and spec function calls in `P` that mention the bound variable. `forall i in 0..n @trigger(f(i)): P` chooses it yourself (keel-proving(7) QUANTIFIERS).
- **The built-ins** (keel-functions(7) BUILT-INS): `unreachable()` is proven never reached (V0014, with a counterexample that reaches it), and nothing after it runs. `panic(msg)` never returns, so its path ends there: nothing after it needs proving, and the function's `ensures` need not hold on that path.
- **A loop** (keel-control(7)): each invariant is proven before the first iteration (V0005). Then every local the loop assigns is forgotten, except what the invariants say. The body is proven knowing the invariants and the condition. At the end of the body and at each `continue`, the invariants are proven again (V0006). After the loop, the prover knows the invariants and that the condition is false, or, after a `break`, what held there.
- **`old(e)`** is `e` at entry. Parameters cannot be assigned, so `old(x)` is `x` for every parameter except what a `&mut` parameter points at: `old(p.len)` is its value at entry. A variable bound inside the clause, by a quantifier or by a `match` pattern, is its own value in `old`: in `ensures match result { Some(f) => !old(self.used[f]) ... }`, `f` is the returned frame.

**Termination** (V0007). Every function terminates (keel-functions(7) TERMINATION):

- **A loop:** its `decreases` was `>= 0` at the start of each iteration, and is smaller at its end. A `for` gets `end - i` automatically. A `while` without `decreases` is V0007.
- **A recursive call,** to the function itself or to another in the same cycle of calls: the callee's `decreases`, with the arguments in place, must be smaller than the caller's at its entry, and `>= 0`. With several `decreases` clauses (one per line: `decreases a` then `decreases b`), the comparison is lexicographic, in order. A recursive function with no `decreases` is V0007 at the call.
- **Exempt:** a function returning `never`. Spec functions and lemmas are not exempt: a spec function that did not terminate could prove `false`.

## MODES

Every expression is in one of three modes. Values may flow from **exec** into **ghost** and **spec**, never back:

| Mode | Where | May use |
|---|---|---|
| exec | function bodies and the expressions that are compiled | exec values |
| ghost | `ghost let` initializers, lemma calls written as statements, lemma bodies, `by` proofs | everything |
| spec | contracts, `assert`, invariants, `where`, `spec fn` bodies, laws | everything |

So compiled code cannot read a ghost variable, call a `spec fn` or a `lemma` for its value, name a `law`, or use `forall`, `exists`, `==>`, `<==>`, `old` or `result`: each of those is `T0010` there. A lemma is called as a statement of its own (`sorted_prefix(a, mid)`), which makes that statement ghost. The spec-only types `int`, `nat`, `seq`, `set` and `map` may not appear in compiled code either: a parameter, return type, field, `let` or cast of one there is `T0012`.

Ghost and spec code may use exec values freely. That is how `ensures result == a + b` talks about the function's own parameters.



There is no `modifies` clause. Only `&mut` parameters can change, and the signature already says which those are:

<!-- test: check W4 -->
```keel
fn inc(x: &mut u32)
    requires *x < u32.MAX
    ensures *x == old(*x) + 1
{
    *x += 1
}
```

After `inc(&mut a)`, the caller knows `a` grew by one and that **nothing else changed**.

## EXAMPLES

```keel
fn find(a: &[u32], key: u32) -> Option<usize>
    requires sorted(a)
    ensures match result {
        Some(i) => i < a.len && a[i] == key
        None    => forall i in 0..a.len: a[i] != key
    }
```

## DIAGNOSTICS

V0001, V0002, V0005 to V0008 and V0012. Each failure includes a counterexample. See [keel-errors(7)](keel-errors.7.md) and [keel-proving(7)](keel-proving.7.md).

## SEE ALSO

[keel-spec(7)](keel-spec.7.md), [keel-control(7)](keel-control.7.md), [keel-proving(7)](keel-proving.7.md)
