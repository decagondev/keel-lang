---
title: keel-spec(7)
section: manual
man: "7"
summary: spec functions, laws, lemmas, ghost code, reveal and fuel.
---

# keel-spec(7)

## NAME

keel-spec: the vocabulary for writing rules

**Available:** W3

## SPEC FUNCTIONS

<!-- test: check W3 -->
```keel
spec fn sorted(a: &[u32]) -> bool = forall i in 1..a.len: a[i - 1] <= a[i]
```

A `spec fn` is a mathematical definition. It is never compiled, may use `int`, `seq` and the other spec types, and must terminate. Exec code cannot call it. Contracts, laws and ghost code can.

**Opacity:** a spec function's body is visible inside its own module. Other modules see only its name, unless a proof says `reveal sorted`. This keeps proofs fast and stable.

**Unfolding and fuel.** Every call of a spec function, everywhere in a proof, is a value of one function: `occ(a, k, i)` in a loop invariant and `occ(a, k, i + 1)` in the next iteration's goal are two points of the same `occ`. A call **unfolds** to its body at those arguments (when the call's `requires` hold), and the calls inside that body are values of `occ` again, unfolded no further. That is **fuel 1**, the default, and it is what a proof by steps needs: the invariant `n == occ(a, k, i)` is kept because `occ(a, k, i + 1)` unfolds to a body that mentions `occ(a, k, i)`.

`reveal f with fuel n` unfolds each call of `f` `n` levels deep (the calls inside the body unfold too, down to depth `n`), in the whole function, lemma or law it is in. It is how a proof sees a fixed number of steps at once: `tri(3) == 6` needs fuel 4. `reveal m.f` (or `reveal f` for an imported `f`), for a function of another module, makes its body visible there, at fuel 1 or the fuel given. Inside a quantifier (`forall i in 0..n: occ(a, k, i) <= i`) a call unfolds once, with the calls inside its body left as values: `occ(a, k, i)` for each `i` is its body, which mentions `occ(a, k, i - 1)`, the same value another call `occ(a, k, i - 1)` has. Pure functions of other modules (std's `cmp` of the integers) are values in a quantifier, the same values their laws are about.

**Pure functions too.** An `fn` with an `=` body and no `&mut` parameters is *transparent* in its own module (keel-functions(7)): in a contract, a law or ghost code, a call of it means its body, unfolded like a spec function's. Its own proof already covers its body's safety, so a law that calls it proves only that the call's `requires` hold.

## LAWS

<!-- test-context
enum State { Open, Closed, Locked }
enum Event { Push, Pull, Lock, Unlock }
fn step(s: State, e: Event) -> State = match s {
    Open => if e == Push { Closed } else { Open }
    Closed => match e {
        Pull => Open
        Lock => Locked
        _ => Closed
    }
    Locked => if e == Unlock { Closed } else { Locked }
}
-->
<!-- test: check W3 -->
```keel
law no_lock_while_open(e: Event): step(Open, e) != Locked
```

A **law** is a named rule that must hold for all values of its parameters. A parameter ranges over every value of its type, with what the type promises (an integer's range, a struct's invariant, a refinement's `where`). The compiler proves it (V0013 on failure, with a counterexample). Once proven, a `pub` law is available as a fact to every module that imports its module (keel-modules(7) PROOFS ACROSS MODULES).

Laws are the main way to state *what a program is for*. They are short, they are kept next to the code, and they are reviewed by humans, while the code beneath them can be written by anyone, or by any agent.

If the solver needs help, add a proof block. `by` starts the line after the rule. The block is ghost code, run before the rule is proven: `reveal`s, lemma calls, `ghost let`s and `assert`s, whose facts the rule's proof may use:

<!-- test-context
spec fn tri(n: nat) -> nat
    decreases n
= if n == 0 { 0 } else { n + tri(n - 1) }
-->
<!-- test: check W3 -->
```keel
law tri_3(): tri(3) == 6
by {
    reveal tri with fuel 4 // tri(3), tri(2), tri(1), tri(0)
}
```

A proof block gives a fixed number of steps, never an induction: a law about every `n` (`tri(n) == n * (n + 1) / 2`) needs a lemma that calls itself, like `sum_split` in std.spec(3).

## LEMMAS

<!-- test-context
spec fn sorted(a: &[u32]) -> bool =
    forall i in 1..a.len: a[i - 1] <= a[i]
-->
<!-- test: check W3 -->
```keel
lemma sorted_prefix(a: &[u32], n: usize)
    requires sorted(a) && n <= a.len
    ensures sorted(a[0..n])
{}
```

A lemma is a ghost function. Its `ensures` is proven once and then **assumed wherever it is called**. Call a lemma as a statement to give a proof the fact it needs:

<!-- test-context
lemma sorted_prefix(a: &[u32], n: usize)
    requires sorted(a) && n <= a.len
    ensures sorted(a[0..n])
{}
-->
<!-- test: check W3 -->
```keel
fn check_front(a: &[u32], mid: usize)
    requires sorted(a) && mid <= a.len
    ensures sorted(a[0..mid])
{
    sorted_prefix(a, mid)
}
```

Lemma calls are erased from the compiled program. A lemma can be `spec` too (`spec lemma`); either way it is never compiled.

## GHOST CODE

<!-- test-context
struct Account { balance: u64 }
-->
<!-- test: check W3 -->
```keel
fn deposit(acct: &mut Account, amount: u64)
    requires acct.balance + amount <= u64.MAX
    ensures acct.balance == old(acct.balance) + amount
{
    ghost let before = acct.balance // proof-only: erased from the compiled program
    acct.balance += amount
    assert acct.balance == before + amount
}
```

Ghost variables help state invariants. They never affect the compiled program. The type checker forbids ghost values from flowing into exec code (T0010).

## SEE ALSO

[keel-contracts(7)](keel-contracts.7.md), [keel-proving(7)](keel-proving.7.md), [std.spec(3)](std.spec.3.md)
