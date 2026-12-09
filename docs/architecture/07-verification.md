---
title: Verification Conditions
section: architecture
summary: How Keel turns code plus contracts into logic. Covers weakest preconditions, loops, calls, encoding and obligations.
---

# Verification Conditions

**Input:** HIR plus ownership facts. **Output:** a list of `Obligation`s, each a closed logic formula that must be **valid** (true for all values), plus a source span and a kind.

This is the core of the language. It is kept small and readable because it is part of the trusted base.

## 1. Modular verification

Each function is verified **on its own**, using only:

- its own `requires` (assumed at entry),
- the **contracts** of everything it calls (never their bodies),
- type invariants and refinements of the values it touches.

```mermaid
flowchart LR
    subgraph verify_f["verifying f"]
        pre["assume requires(f)"] --> body["f body"]
        body --> post["assert ensures(f)"]
        body -->|"call g(x)"| gc["assert requires(g); havoc &mut args; assume ensures(g)"]
    end
    g_contract["contract of g"] -.-> gc
```

This is what makes proofs **scale** (each query is small) and **stable** (editing `g`'s body never breaks `f`'s proof, only editing `g`'s contract can).

## 2. Weakest preconditions on structured HIR

The generator computes `wp(stmt, Q)`, the condition that must hold before `stmt` so that `Q` holds after it.

| Statement | wp(stmt, Q) |
|---|---|
| `x = e` | `defined(e) ∧ Q[x := e]` |
| `s1; s2` | `wp(s1, wp(s2, Q))` |
| `if c {s1} else {s2}` | `(c ⇒ wp(s1,Q)) ∧ (¬c ⇒ wp(s2,Q))` |
| `assert p` | `p ∧ Q`, where `p` becomes its own obligation |
| `assume p` (trusted) | `p ⇒ Q` |
| `return e` | `ensures[result := e]` |

`defined(e)` collects the **safety obligations** of evaluating `e`: overflow, division by zero, index in bounds, cast in range, shift amount in range, and callee preconditions.

To avoid exponential formula growth across sequential `if`s, the implementation **passifies** first. It converts to SSA-style assignment-free form (`x1 = x0 + 1`) and introduces a named definition per variable version, the standard Boogie/Why3 technique, so formula size stays linear.

## 3. Loops

```mermaid
flowchart TD
    A["before loop"] --> B["obligation: invariant holds on entry (V0005)"]
    B --> C["havoc every variable assigned in the loop body"]
    C --> D["assume invariant ∧ condition"]
    D --> E["run body"]
    E --> F["obligation: invariant holds again (V0006)"]
    E --> G["obligation: decreases strictly smaller and >= 0 (V0007)"]
    C --> H["assume invariant ∧ ¬condition"]
    H --> I["continue after loop"]
```

- **Havoc** means forgetting everything about the variables the loop modifies, except what the invariant says. The set of modified variables is computed syntactically, and `&mut` parameters count as modified.
- **`for` loops** get their range invariant and `decreases` automatically (from HIR desugaring), so most `for` loops need no annotations at all (P3).
- `break` jumps to the after-loop state. `continue` must re-establish the invariant.

## 4. Calls and `&mut`

```keel
fn inc(x: &mut u32)
    requires *x < u32.MAX
    ensures *x == old(*x) + 1
```

At a call `inc(&mut a)`:

1. Obligation: `a < u32.MAX`, the callee precondition (`V0001`).
2. Introduce a fresh `a'`. Assume `a' == a + 1`.
3. Continue with `a := a'`.

Nothing else changes. Ownership guarantees there is no other path to `a`.

## 5. Termination

- Loops need `decreases` (inferred for `for`).
- Recursive functions need `decreases` on the function. Each recursive call must strictly decrease it (`V0007`).
- Functions returning `never` (kernel main loops) are exempt, and may use `loop { }`.
- Spec functions and lemmas must terminate too. Otherwise a non-terminating spec function could "prove" `false`.

## 6. Encoding into logic

| Keel | Logic IR / SMT sort | Notes |
|---|---|---|
| `u8..u64`, `i8..i64`, `usize` | `Int` with range facts | Range facts are added for every variable of that type. This is solver-friendly and avoids bit-vectors. |
| `int`, `nat` | `Int` (with `>= 0` for `nat`) | |
| `bool` | `Bool` | |
| `[T; N]`, `&[T]`, `seq<T>` | `(Seq T)`, encoded as `(Array Int T)` plus length | |
| `struct` | `Int` handle, fields as uninterpreted functions | As built: section 14 (not SMT datatypes) |
| `enum` | `Int` handle, a variant number and payloads as functions | `match` is an `if` chain on the variant number: section 14 |
| `spec fn` | uninterpreted function plus a definitional axiom | The axiom is visible only to its module, or after `reveal f` (see §7) |
| `+% -% *%` | `mod 2^n` arithmetic | |
| `& \| ^ << >>` | uninterpreted plus axioms by default, or exact bit-vectors inside `@bitvector` functions | ADR-0006 |

**Why `Int` instead of bit-vectors?** Most systems obligations are linear integer facts (`i < len`, `a + b <= MAX`), which SMT integer arithmetic handles in milliseconds. Bit-vectors make those same facts much slower. Bit-level code opts in explicitly with `@bitvector`.

## 7. Quantifiers and opacity, for stable proofs

- `forall i in a..b: P(i)` is encoded with the bound as a guard. **Triggers** (the patterns that tell the solver when to use a quantifier) are chosen automatically from array reads and spec-function calls in `P`. `forall i in 0..n @trigger(a[i]): P` can override this.
- **Spec function bodies are opaque outside their module** unless `reveal f` is used in a proof block. This keeps solver contexts small, which is the main source of instability in SMT-based verifiers.
- Recursive spec functions unfold to depth 1 by default (`fuel`). `reveal f with fuel 3` raises it.

## 8. Obligation kinds

| Code | Obligation |
|---|---|
| V0001 | callee precondition |
| V0002 | postcondition |
| V0003 | arithmetic overflow / underflow |
| V0004 | index in bounds |
| V0005 | loop invariant on entry |
| V0006 | loop invariant preserved |
| V0007 | termination (`decreases`) |
| V0008 | `assert` |
| V0009 | division / remainder by zero |
| V0010 | cast in range |
| V0011 | solver returned unknown / timeout (always an error) |
| V0012 | type or struct invariant |
| V0013 | `law` claim |
| V0014 | `unreachable()` reachable |
| V0015 | shift amount ≥ bit width |

```cpp
struct Obligation {
    ObligationKind kind;
    Span           span;          // where to point the user
    DefId          in_fn;
    logic::Formula goal;          // must be valid
    logic::Context ctx;           // assumptions, declarations
    std::vector<SourceVar> vars;  // for mapping counterexamples back
};
```

## 9. Laws

A `law` is a top-level claim that is proved like a function with no body:

```keel
law push_pop(r: Ring, x: u32):
    r.len < CAP ==> pop(push(r, x)).value == front_or(r, x)
```

It becomes a single obligation: `∀ params. claim`, with an optional `by { ... }` proof block of ghost statements and lemma calls as hints. Once proven, a law becomes an axiom available to every module that imports it.

## 10. Laws about the VC generator itself

These are long-term targets, proven in Keel after self-hosting (wave 7). Until then they are property-tested:

- **Soundness smoke tests**: a corpus of known-buggy programs in `tests/proofs/must_fail/` must each produce the expected `V` code. A sound VC generator never accepts them.
- **Completeness smoke tests**: `tests/proofs/must_pass/` must verify.
- **Mutation testing**: mutate verified examples (flip `<` to `<=`, drop an invariant). Each mutant must fail. A mutant that still verifies means either the spec is weak or the VC generator is unsound.

## 11. As built (KEEL-032, KEEL-033: `keel/vc.h`, `keel/proof.h`)

- **Forward symbolic execution over passified values**, equivalent to WP over the passified program of §2:
  - every `let`, assignment, `if` join and call result is a fresh logic variable (`x@1`) defined by an equality
  - a fresh definition constrains nothing else, so definitions and type ranges are **facts** shared by every obligation of the function
  - a path carries the branch conditions taken and every fact assumed on the way (requires, callee ensures, goals already proven)

  An obligation is `facts ∧ path ⇒ goal`. Formulas stay linear in the code: an `if` costs one `ite` per local it changes, not a copy of the rest of the function.
- **Prove, then assume.** `check()` makes an obligation, then assumes its goal on the path. This is sound because every obligation is proven, and it is what lets a later operation rely on an earlier one (`x + 1` after `x < 10`).
- **Calls** follow §1: the callee's `requires` are obligations (V0001, labelled with the clause). Its result is a fresh variable with its type's range, and its `ensures` hold afterwards. A `spec fn` call expands the body. Inside its own expansion a recursive call is an uninterpreted function of its arguments (fuel 1, §7). A function from another module (std, until KEEL-025) has no precondition and any result of its type.
- **Each `ensures` clause is its own obligation** at each return (V0002), with the return as a related label. A failure says which clause, on which path.
- **Machine arithmetic (KEEL-033).** In exec code:
  - `+ - *` and unary `-` must fit their type (V0003)
  - `/` and `%` must not divide by zero or, for signed types, compute `MIN / -1` (V0009)
  - `as` must keep the value (V0010)
  - a shift amount must be in `0..bits` (V0015)

  `+% -% *%` are `mod 2^n` (signed types read back from two's complement) with no obligation. Division is Keel's truncating division, built from SMT-LIB's Euclidean `div` on magnitudes. Bitwise operators and shift results are any value of their type (exact with `@bitvector`, W2). In spec and ghost code arithmetic is mathematical and nothing is checked (keel-arith(7)).
- **Nothing is skipped.** A value the prover cannot represent (a `str`, an array, a reference, a construct a later wave lowers) is *unknown*, and a goal that needs an unknown is an `Unsupported` obligation, V0011, naming the construct and its wave. So is an assignment through a reference (KEEL-042, W4), and indexing a `str` (W6). (Loops were here until KEEL-036, and indexing, arrays and quantifiers until KEEL-037: sections 12 and 13.) An unrepresentable value never becomes "some value": that would turn "not supported yet" into a false counterexample.
- **Counterexamples.** Each obligation records the source variables in scope at their current versions (`SourceVar`), so a model's values are reported under source names (KEEL-034).
- **The corpus** is `tests/proofs/`, run by ktest. `must_pass/` proves everything; each `must_fail/` file fails with exactly its EXPECT-CODEs, one file per V code (VC-001).

## 12. As built: loops and termination (KEEL-036)

**The loop rule** (section 3), in the forward executor of section 11:

1. **Entry.** Each invariant is an obligation in the state before the loop (V0005), then known.
2. **Havoc.** Every local the loop may change gets a fresh version, with only its type's range as a fact. The set is syntactic: a local assigned anywhere in the body or the step, in any branch or nested loop, or as the root of an indexed or dereferenced place. What the path knew about the old versions stays true *of the old versions*, so facts about locals the loop does not touch carry through untouched (keel-control(7)).
3. **Head.** The invariants are assumed. The condition is evaluated once in this state, so its own obligations (a call's `requires`, an operation's safety) are proven for every iteration.
4. **One iteration.** The body runs with the condition assumed. Its end and each `continue` are the same point: the step runs (a `for`'s increment, whose `break` ends `a..=b` at `b`), then every invariant is proven again (V0006). If the step `break`s, that is an exit, not an end of iteration. Then `0 <= D_head ∧ D_now < D_head` is proven (V0007), where `D_head` is the measure in the head state.
5. **Exits.** The head with the condition false, and each `break`'s state. One exit is the state after the loop. Several are joined like an `if` with more branches: every local in scope that differs gets a fresh version, and the path gains `∨ₖ (pathₖ ∧ ⋀ v = vₖ)`. Exits are not assumed exclusive, since an unrepresentable condition adds nothing to the path, so no exit's value is chosen by an `ite` over conditions that might overlap.

**The `for` invariant** generated by lowering is `i == start || (start <= i && i <= end)` (05-type-checker.md section 6). With the condition false it gives `i == end`, or `i == start` for an empty range, which is what keel-control(7) promises. Its measure is `end - i` as an `int`.

**Termination of calls.**

- `generate()` computes the call graph from every function's body and clauses, and from it each function's *cycle*: the functions it reaches that reach it back.
- A call to a function in the caller's cycle is a V0007 obligation: the callee's measures, at the arguments, are lexicographically below the caller's measures at its entry, each compared component `>= 0`. Several `decreases` clauses are the components, in order.
- A missing measure on either side is a V0007 whose goal is `false`, with no counterexample listed, since any state would be one.
- Only calls written in the function's own body count. The calls inside a spec fn's expansion are not the caller's, so no obligation is made there. Each step of a decreasing measure decreases, so such obligations would hold, but they would only add work.
- Spec fns are now run too: a definition makes no claim, but a recursive one must terminate (otherwise it could prove `false`), and the functions it calls must have their `requires` met.

**Exempt:** a function returning `never`. `@may_diverge` waits for attributes (W5, KEEL-083), and `loop { }` waits too (Q-14 in OPEN_QUESTIONS).

**Not yet:** `&mut` parameters as modified variables (KEEL-042, W4), and indexed assignment (KEEL-037). The second is already in the modified set, so its havoc is right when KEEL-037 makes the assignment itself provable.

**Counterexamples** for V0006 and V0007 list the variables at their end-of-iteration versions. A loop index that the step moved is listed only when the goal mentions its stepped version.

## 13. As built: arrays, slices and quantifiers (KEEL-037)

**Sequences without a sequence sort.** The logic IR has `Bool` and `Int` only, and section 6's `(Seq T)` would need a new sort through the printer, the normalizer, the evaluator and both solver paths. Instead an array or slice value is an `Int` **handle** `h`, read through two uninterpreted functions:

| Term | Meaning |
|---|---|
| `%len(h)` | its length |
| `%at(h, i)` | element `i` (`%atb` when the elements are `bool`; a nested array's elements are handles) |

The `%` keeps them out of user names, since spec fns print as applications too. Each fresh handle of a type comes with that type's facts, as a machine integer comes with its range:

- `%len(h) == n` for `[T; n]`, or `0 <= %len(h) < 2^64` for a slice
- `forall j. range_T(%at(h, j))`, with trigger `%at(h, j)`

The element facts are not guarded by the length. An element out of bounds is a value nothing reads, so constraining it is consistent with every program.

**New values are new handles,** defined from the old ones. That makes arrays values (`b = a` shares the handle, and a write to `b` makes `b` a new one):

| Construct | The new handle `u` |
|---|---|
| `[a, b, c]` | `%at(u, k) == value_k` |
| `[x; n]` | `forall j. 0 <= j < n ==> %at(u, j) == x` |
| `a[lo..hi]` | `%len(u) == hi - lo`, `forall k. %at(u, k) == %at(a, lo + k)` |
| `a[i] = v` | `%len(u) == %len(a)`, `%at(u, i) == v`, `forall j. j != i ==> %at(u, j) == %at(a, j)` |

`a[i][j] = v` updates the inner array, then writes that back into the outer one, out to the local. The place is evaluated once, before the value, and its indexings are remembered, so `a[f()] += 1` calls `f` once and reads the element it writes.

**Bounds** (V0004, compiled code only):

- `0 <= i < %len(a)` for `a[i]`
- `lo <= hi <= %len(a)` for `a[lo..hi]` (`hi + 1` for `..=`)

`.len` of an array is its constant. In specs an index makes no obligation.

**References are read through.** `&a`, `&mut a` and `*p` are the value itself, so a `&[T; n]` passed as a `&[T]` is the same handle, with its length fact. A `&mut` argument is the one place a callee changes the caller's state:

1. After the call, the callee's parameter is a fresh value. The callee's `ensures` are read with `*p` as that value and `old(*p)` as the value before.
2. The caller's local becomes the fresh value when it was passed whole (`&mut x`). Otherwise, as in `&mut a[i]`, the whole local is forgotten.

This is sound now. The callee side (proving a write through `&mut`) is KEEL-042's: until then such an assignment is V0011.

**Quantifiers.**

- `forall i in lo..hi: P` becomes `forall i. lo <= i < hi ==> P` (`<=` for `..=`). `exists` becomes `exists i. lo <= i < hi && P`. A typed binder's guard is its type's range.
- **Pure mode inside the body.** Every expression in the body is a term of the bound variables. `define()` returns its value instead of naming it, and no fresh variable is made. Otherwise an `if` or a `let` inside would become one global variable, tied to a separate free copy of `i`. That shortcut is not unsound: the solver picks the free copy adversarially, so it is stronger in goals and weaker in assumptions. But true per-`i` facts would fail to prove. A literal or slicing inside a quantifier is unknown, so a goal needing it is V0011.
- **`old(e)` inside a quantifier** keeps the bound variables: they are not "at entry".

**Triggers.** A quantifier's trigger list is one multi-pattern: every term must match at once.

- `@trigger(e)` is used as written.
- Otherwise the trigger is the smallest function application that mentions every bound variable. `b[i]` beats `a[b[i]]`, so the fact fires whenever `b[k]` appears.
- When no single application covers every bound variable, it is the fewest that together cover them. With none at all, the solver chooses.
- A term inside an inner quantifier qualifies when it does not mention that quantifier's own variables.

**Counterexamples.** For an array or slice in a counterexample, `check()` adds query constants equal to `%len(h)` and its first 8 elements. These are definitions of fresh names, so they constrain nothing, and the model reports them: `a = [0, 0, 1]`, `[1, 2, ...]` past the 8th element, or `<n elements>` for nested arrays.

## 14. As built: structs, enums, `match`, invariants and refinements (KEEL-040)

**Handles, not SMT datatypes.** Section 6 planned one SMT datatype per struct and enum. That would need datatype declarations in the logic IR, its printer, normalizer and evaluator, and both solver paths, for little gain: a constructor's injectivity is the one thing a datatype gives that the prover uses. As with arrays (section 13), a struct or enum value is an `Int` handle read through uninterpreted functions, named after the type's instance so that `Option<u32>` and `Option<bool>` cannot share a function of a different sort:

| Function | Meaning |
|---|---|
| `%Range.lo(h)` | field `lo` of struct value `h` |
| `%Option<u32>.tag(h)` | the variant number of enum value `h`, `0 <= tag < n` |
| `%Option<u32>.Some.0(h)` | payload 0 of variant `Some` (meaningful when `h` is a `Some`) |

**A handle's identity means nothing.** Two handles with equal fields are equal values, and two equal handles are never assumed. So `a == b` on structs is field by field, and on enums it is "same variant number, and same payloads of that variant" (`equal()`). That replaces datatype injectivity. Comparing the handles themselves would be unsound in both directions: two literals with the same fields would differ, and nothing else would.

| Construct | The new handle `u` |
|---|---|
| `S { f: v, ... }` | `%S.f(u) = v` for each field |
| `Some(x)`, `None` | `%Option<T>.tag(u) = k`, `%Option<T>.Some.0(u) = x` |
| `p.f = v` | `%S.f(u) = v`, every other field `%S.g(u) = %S.g(p)`, and `p` becomes `u` |

A fresh handle gets its type's facts like any fresh variable: every field's range, the variant number's range, and every payload's range (`adt_range()`).

**`match` is an `if` chain.** Arm i runs when its pattern matches, its guard holds, and no earlier arm ran. `matches()` turns a pattern into a test and binds its variables: a variant pattern tests the variant number and recurses into payloads, a struct pattern recurses into fields, a literal or range pattern compares, a binding binds. The arms that go on are joined as `if_expr` joins its branches. After the last arm nothing is left: the checker proved the match exhaustive (T0005), so that path is infeasible. A pattern's variables are bound variables while its arm is proven, so `old(self.used[f])` inside `Some(f) => ...` keeps `f` (`walk_bindings()`).

**Writes through `&mut` parameters.** The VC treats a reference's term as the value it points at (section 13), so `self.lo = 5` in a `&mut self` method rebinds the parameter. At each return the parameter's final value is what the caller gets after the call (section 4). Writes through any other reference stay V0011 (KEEL-042, W4): a local `let r = &mut x` would need an alias analysis.

**Invariants and refinements** (V0012, `Kind::TypeInvariant`). Lowering gives each struct invariant and each `where` clause a `hir::Predicate`: a body over a `self` local. `predicate(p, v)` translates it with `self` bound to `v`.

| Proven where a value flows in (`require_value()`) | Assumed where it comes from (`assume_value()`) |
|---|---|
| a struct literal, in compiled code | a parameter at entry |
| a field assignment, unless the base is `self` in a `&mut self` method | a call's result |
| each return: the result, and what a `&mut` parameter points at | a `&mut` argument after the call |
| a call's argument (a refinement; a struct's invariant when it is a broken `self`) | a field read |
| `let p: Port = e`, `p = e` for a refined `p`, a refined field set | |

Assumptions go on the path, not in the global facts: a value being built has not proven anything yet. Inside a quantifier (`pure_ > 0`) nothing is assumed or proven, since a value there is a term of the bound variables, not one fact. Inside a `&mut self` method, assigning `self`'s fields does not prove the invariant, and passing `self` to another function does. That is the window in which a method may break and restore it (`shift` in `tests/proofs/must_pass/methods.kl`).

**Counterexamples.** For a struct or enum, `check()` adds query constants for its fields, or for its variant number and every payload, and the proof engine renders `P { x: 0, y: 1 }`, `C(3, true)` or `None`. A part that is itself a struct, an enum or an array is shown as `..`.

**Not yet:** generic structs (only `Option` and `Result` are generic in W3); a struct built inside a quantifier (V0011); a field of a type the prover cannot represent, such as `str` (V0011 where it is needed).

## 15. As built: spec fns, fuel, laws and transparency (KEEL-041)

**One function per spec fn (Q-15).** Section 7's "unfold to depth 1" was first built as inline expansion: a call *was* its body, with the body's own recursive calls opaque. Two call sites then never met. `occ(a, k, i)` in an invariant expanded to a body over `occ(i - 1)`, and `occ(a, k, i + 1)` in the next iteration's goal to a body over `occ(i)`, so the invariant could not be kept. Now every call is the application `occ(a, k, i)` of one uninterpreted function, and unfolding adds a fact at those arguments:

    requires_g(args) ==> g(args) == body_g[args]

`expand()` evaluates the body with the arguments bound and adds the equation to the facts. Inside the body, g's calls are applications again, unfolded while `depth_[g] < fuel`. The equation is guarded by g's `requires`: g's termination (V0007) is proven only under them, so an unguarded equation at other arguments could be an inconsistent definition (`f(n) == f(n) + 1`). The call site still proves the `requires` (V0001). Inside a quantifier (`pure_ > 0`) an equation over bound variables cannot be one fact, so the call is its body there, as before.

**Fuel.** `reveal f with fuel n` in a function, lemma or law sets `fuel_[f] = n` for the whole of it (`Function::reveals`, collected by lowering). The default is 1. A `reveal` only adds definitional facts, so where it stands does not affect soundness.

**Transparent pure functions** (keel-functions(7)). A fn with an `=` body and no `&mut` parameter is `Function::transparent`. In a spec (a call whose mode is not exec, or any call inside a transparent body being unfolded) its call unfolds like a spec fn's. Its body is exec code whose safety its own proof covers, so while unfolding it, `quiet_ > 0`: `check()` assumes its goal instead of proving it, and `unsupported()` reports nothing (an unknown value still makes the spec's goal unknown, reported where it stands). A method's function is named with its type (`Ring.is_empty`), since two types may have methods of one name.

**Laws** are lowered to a ghost `hir::Function` with `is_law`. Its body is the `by` block (or null), its one `ensures` the rule, and its parameters spec locals. `run()` treats it like any function: parameters with their types' facts and invariants, the body run, then the rule proven as `Kind::Law` (V0013) instead of V0002. Making a proven law a fact for importers needs modules (KEEL-025).

**Values built in a quantifier.** No fresh handle can be one value for every bound variable (section 14). So a variant or struct literal there is a constructor function (`%Light.mk.Red`, `%Option<u32>.mk.Some(x)`). Its fact is stated once per constructor: `forall xs. tag(mk(xs)) == k && payload_j(mk(xs)) == x_j`, triggered on `mk(xs)`, and a plain fact for a constant.

**Quantifiers over structs and enums.** An `Int` handle binder does not range over the type's values: nothing forces a handle with `Pull`'s variant number to exist, so `exists (e: Event): ...` could be "false" in a model with no such handle. So `shapes()` splits a struct or enum binder into the type's shapes. An enum binder becomes one case per variant, a struct binder one case with a bound variable per field, recursively, each with its invariant. The quantifier is the conjunction (`forall`) or disjunction (`exists`) over all combinations, capped at 64. Every value of the type is one of its shapes, since a value is nothing but its parts (section 14). `exists (a: Event, b: Event)` is 16 cases with no quantifier left at all.

**Triggers.** An unfolded transparent body puts `if`s inside applications. SMT-LIB patterns may not contain them, so `matchable()` keeps only terms of applications and arithmetic as trigger candidates.

**Across modules (KEEL-025).**
- Every `hir::Function` knows its module.
- `expand()` treats another module's spec fn as opaque unless the function being proven reveals it (`hidden`).
- A transparent fn is transparent only to its own module.
- `imported_laws()` adds, for each `pub` law of a module the proven function's module `use`s, the fact `forall params. rule`. The parameters are handle binders with their types' facts and invariants: the law was proven for every value, and a fact over handles applies to whatever terms the proof has. Laws use the `split = false` shapes.
- For the same reason a `forall` binder of struct or enum type is one handle again (with its invariant in the guard). Only `exists` splits a binder into its type's shapes, since its witness must exist.
- Names in the logic are qualified by module (`shapes.geom.dist`, `%shapes.geom.Pt.x`), the root's not.

## 16. As built: seq, set and map (KEEL-096)

**Sequences reuse arrays.** A `seq<T>` is an `Int` handle read through `%len` and `%at`, like an array (section 13). `seq_type()` admits it, so indexing, slicing and `.len` are the array code. `seq.of(a)` is `a`'s own handle: its length and elements, nothing copied. A seq's only range fact is `len >= 0`.

**Built sequences are terms.** In a spec, `a[i..j]`, `s.push(v)`, `s + t`, `s.update(i, v)` and `seq.empty()` are function terms of their operands (`%slice.iii(a, i, j)`), each with its defining facts stated once (`built()`). Two writings of `a[i..j]` are one term, so a spec fn of it, `sorted(a[i..j])` in a lemma's `ensures` and in its caller, is one value. Fresh handles made two values that only extensional reasoning, which the solver does not do, could relate. Inside a quantifier the term is still built, and since KEEL-128 its facts are stated there too, for every value of the enclosing binders the term mentions, triggered by the term (`define_in_quantifier`, as for a spec fn's call, BUG-0048). Arrays in compiled code keep their fresh handles.

**Sets and maps** are handles with uninterpreted functions named by sort:

| Function | Meaning |
|---|---|
| `%in.<s>(h, x)` | `x` is in set `h` |
| `%card(h)` | its size, `>= 0` |
| `%dom.<s>(m, k)` | `k` is a key of map `m` |
| `%val.<s><s>(m, k)` | its value |

An insert or remove is a fresh handle whose membership is a quantified fact over the old one's. Its size is the old size, plus or minus one unless the element was there already. `m.keys()` is a set whose members are `m`'s keys.

**Equality is extensional** (`collection_equal()`):
- seqs: the same length and elements;
- sets: the same members and size;
- maps: the same keys and values.

**Equal values are one value (KEEL-128).** Equality stays extensional, but a compared pair of seqs or maps is also bridged to one handle, `same elements ==> a == b`, as struct pairs are (`same_handle`, BUG-0046): only the pairs a proof compares, under the enclosing binders. Then a spec fn of one is a spec fn of the other, which std.intern's hashes need (`fnv(text) == fnv(seq.of(s))` from `text == seq.of(s)`). Merging two handles is sound only if no fact distinguishes extensionally equal values, so every fact about elements is now guarded by the range: a slice's elements, `update`'s frame (spec and compiled), and a map's values (only at its keys, for insert and remove). `proofs/must_fail/equal-values-soundness.kl` holds four ways a stray fact would prove `false`. A map's values also get their type's range (`range()`), as a seq's elements do.

**`if` joins keep branch facts** (found by std.spec's induction): what a branch learned (an assert, a lemma's `ensures`, a callee's) holds after the join as `c ==> learned`. Before, it was dropped, which is sound but loses an induction step's hypothesis. A `match` join still drops what an arm learned.

**std modules** are Keel source embedded in the compiler (`std/*.kl`, `driver/std_sources.cpp`). A `use std.x` whose source exists loads it as a module of the program, and it is proven like any other.

## 17. As built: generic instances (KEEL-090)

Lowering monomorphizes: a call of a generic method becomes a call of its instance for the call's type arguments (`instances_`). Each instance is a function with a DefId past the resolver's, a `Function::instance` label (`<u32>`), and every type substituted while its body and contracts are lowered (`subst()` in `type_of` and `raw_def_type`). The generic itself is never lowered. So the VC and the backend see only concrete functions: an instance's body is proven in the program that uses it, and its callers use its contract. Names carry the label: `unwrap_or<u32>` in the logic, `..._unwrap_or___u32_` in C.

**Short-circuit operands keep what they learned:** `a && f(x)`'s right side (a callee's `ensures`, a proven `requires`) holds afterwards under `a` (under `!a` for `||`), as an `if` branch's does (section 16). `Some(x).is_some() && b.is_none()` needed it.

## 18. As built: `&mut` of a field (KEEL-057)

A `&mut s.f` argument (a path of fields from a local or a `&mut` parameter) writes the callee's new value back to that field, as `s.f = v` would: the other fields are kept, and `s`'s invariant is proven again (V0012) at the argument. The write happens after the callee's `ensures` are assumed, since the invariant usually needs them (`hi.x` kept, so `lo.x <= hi.x` still holds). Anything else (`&mut a[i]`, a path through another reference) still makes the root local new. `run/data.kl`'s `bump(&mut s.to)` needed it.

## 19. As built: test blocks (KEEL-060)

A `test "name" { }` block lowers to an exec function with no name or parameters, returning `()`, its string in `Function::test_name`. Its body is proven like any function's: its own name in obligations and `--smt-out` files is `test`. `expect(c)` is a builtin with no obligation: after it the path assumes `c`, which is sound because a false `expect` stops its test at run time (keel-test(1) Proving). `tests/proofs/must_pass/tests.kl` and `must_fail/tests-soundness.kl` pin both halves: an `expect` before an operation helps it, one after does not.

## 20. As built: references in proofs (KEEL-042)

A reference's value is what it points at, as for a `&mut` parameter since KEEL-040. What the borrow checker (KEEL-072) guarantees makes the rest exact: while `r` lends a place, nothing else touches it.

- **Targets.** `let r = &mut p` (or `r = &p`, or `&mut (*self).f` through a `&mut` parameter) records `p` in the proof state (`State::targets`) when the prover can name it again: a local, its fields, and indexes that are locals or literals, each index's value frozen at the borrow.
  - A write through `r` updates `r`'s value, then writes it back to `p` (`write_target`), rebuilding the containing values from their current state with the frozen indexes. A struct's invariant is proven as for a direct assignment.
  - A target survives a join only when every incoming path agrees, and a loop head drops the targets of references the loop rebinds.
- **Points-into.** `points_`, found once per function (flow-insensitive, to a fixpoint over lets, whole assignments and `match` bindings), is for each local the locals its `&mut`s may point into. Only values whose type has a `&mut` count: `a[0]` and `&n` reach nothing.
  - A write through a reference with no target makes those locals unknown.
  - A payload's `&mut` from a parameter points into nothing local: a write through it changes only its own value.
- **Calls** (BUG-0035):
  - A direct `&mut` argument is exact, as before. A reference variable passed as one writes its new value back to what it borrows.
  - Any other argument whose parameter type has a `&mut` in it makes every local it may point into unknown.
- **Loops** (BUG-0036): the changed set is the assigned locals, plus every place the body takes or passes `&mut` of (`lent`), closed over what changed references borrow (`reaches`).

A new way of changing memory must be added to both the call rule and the loop rule. They share `roots` so that one place decides what may change.

`tests/proofs/must_pass/references.kl` (including swap) and `must_fail/references-soundness.kl` pin both halves.

## 21. As built: generic code of your own and `?` (KEEL-027)

Nothing new is proved generically. Every generic function the program uses is an instance by the time the VC runs (section 17), and since KEEL-027 that includes free functions and instances of generic structs and enums.
- **Generic ADTs.** A struct field of a generic type has its instance's type through `field_type`, as an enum payload has through `payload_type`. That covers sorts, ranges, equality, struct literals, refinements and counterexamples. Each instance is its own family of functions (`%Pair<u8, bool>.first`).
- **`?`.** It is a `match` with an arm that returns (architecture 05 section 7d). So the early return must establish the `ensures`, and what follows knows the payload was the success variant.
- **Pinned by:** `must_pass/generics.kl` (swap and max at several types, a generic struct and enum with methods, `?` on Option and Result), and `must_fail/generics-soundness.kl` (8 traps: a false generic contract fails for its instance, a caller knows only the contract, `?`'s early return, and what is known after it).
- **Facts on every path (BUG-0039, found here).** `facts_` holds on every path, so a fact there may only constrain the variable it defines.
  - The range of a variable defined as a value (`let x = c - 48`) constrains its value, and so `c`. It is therefore not a fact: the value's range is what its own path's obligations proved.
  - Struct and variant handles likewise get no range. Their parts' ranges are their values'.
  - A variable with no value (a parameter, a result, a havoc) keeps its range, which constrains only itself.
  - Pinned by `must_fail/facts-on-paths.kl`.

## 22. As built: trait laws (KEEL-028)

- **Per impl.** A trait's law is proven for each impl the program has (architecture 05 section 7e), as the postcondition of its law function at `Self` := the impl's type. A failure is T0020 (`Kind::TraitLaw`) at the impl's type, related to the law: "law `consistent` of `Ord` may not hold for `Skew`".
- **As facts.** Every proven law instance is a fact in every proof (`trait_laws`), so generic code at that type relies on it: `before<u32>` uses antisymmetry. In these facts a call of a transparent pure fn is its uninterpreted value (`as_values_`), not its inlined body, so the fact is about the same terms as the call sites'.
- **Named pure calls.** A call of a transparent pure fn in compiled code has its result defined, with its type's range, and equal to that value (`uf_name(g)` applied to the arguments), so two calls with the same arguments agree and every law about the fn applies.
- **Lazily for std.** std's impls for the integers and `bool` (`std/core.kl`) are proven only in programs that use them, as std's generic code is (section 17); `regress/prove/unused-generics` proves `max<u8>` with the six laws of `Eq` and `Ord` for u8.
- **Pinned by:** `must_pass/traits.kl` (34 obligations: user impls and their laws, generic code over them, each operator as `eq` or `cmp`, a recursive impl method, the std laws for u32), `must_fail/traits-soundness.kl` (8 traps: a contract an impl breaks, false laws, a caller knowing only the trait's contract, `==` in contracts being identity), and `run/traits.kl`.

## 23. As built: Vec and Box as their models (KEEL-074)

- **Models.** `ty()` reads a type through `Module::models`: a Vec<T> is a seq<T>, and a Box<T> is a T, everywhere the VC asks what a type is. That covers its sort, its handle's facts, `==`, ranges and counterexamples (`v = [1, 2]`). So two vectors with the same elements are equal, as their contracts promise, and nothing about a Vec depends on how it is stored.
- **`view`** is a trusted spec function: its value is its receiver (`expand`).
- **Trusted functions** have no body to prove. Each call assumes the callee's contract, as any call does. Their contracts are the trusted base of std.vec and std.box, counted with their C (`regress/cgen/trusted-budget.ktest`).
- **Pinned by:** `must_pass/vec.kl` (33 obligations: pushes that may fail, a loop summing through `get` with an invariant over the seq, `pop`, `set`, `as_slice`, two vectors built alike equal, two boxes of one value equal, a Box round trip, generic `A: Alloc`), and `must_fail/vec-soundness.kl` (8 traps: an index past the end for `get` and `set`, a push taken as done, a pop thought to keep the length, unequal vectors or boxes thought equal, a Box's old value after `set`, a Box that could not be made).

## 24. As built: laws assumed where they are reached (KEEL-091)

Imported and trait laws are no longer pushed onto every obligation's facts. `bundle()` keeps each law's fact, with the side facts made while stating it (an enum's tags), apart, together with the uninterpreted functions it applies. `relevant()` gives an obligation every ordinary fact, then each bundle whose functions are reached from those facts, the path, the goal or a bundle already taken, iterated to a fixpoint, then the path.

This is sound: an obligation proven from fewer assumptions is proven. It is complete for what laws are for, because a law constrains only its own functions, so a goal that never reaches `cmp` gets nothing from `cmp`'s laws. The cost it removes was real: the `Int` bound brings std.core's Ord and Eq laws for each integer type in use. Their quantifiers turned Z3 away from its nonlinear arithmetic, and a product lemma that proved in 60 ms alone timed out in std (`regress/prove/law-relevance.kl`).

## 25. As built: what sorting needed (KEEL-092)

Proving std.slice's sorts generic over `T: Ord` found these gaps. Each is fixed in `vc.cpp` and has its own test (living/BUGS_AND_MITIGATIONS):

- **std.core is visible everywhere.** Its laws are facts in every module, as if imported (`imported_laws`). Its `=`-bodied functions expand at every call, exec code included (`expanded`, and `expand`'s `hidden`). So `x.cmp(&y)` at `u32` is `if x < y { Less } ...`, and a sort at an integer type reasons in arithmetic.
- **Imported laws are stated as values,** like trait laws (BUG-0045).
- **Inside a quantifier**, a spec call's definition is stated, quantified over the enclosing binders it mentions (`enclosing_`) and triggered by the call. A pure call of another module is its value (BUG-0048). `reveal f` reaches a generic's instances through `Function::generic`.
- **Struct equality bridges to one value per compared pair** (`same_handle`): `fields equal ==> a == b`. One fact for every handle would starve the model finder (BUG-0046).
- **A match keeps what its arms learned** under each arm's condition, and that one of the arms that went on ran (BUG-0047).
- **An `@trigger` the logic cannot match** (a `/` is an `if` there) falls back to the automatic one, instead of a query the solver rejects.

**What was tried and dropped.** Two things: a fact for every struct handle (`h == mk(fields of h)`), which starved the model finder; and triggering laws like transitivity only by all of their terms at once, which was needed only while BUG-0049 gave every quantifier weight 0.

**Snapshots.** `ghost let s = *a` takes a slice's values, while `ghost let s = a` borrows the slice and changes with it. The sorts' proofs keep `start` and `mid` that way, and std.slice(3) says so.

## 26. As built: trusted code (KEEL-080)

- **A trusted fn with a body** (`Function::unverified`) gets no FunctionVc: its body is never proven, and its callers assume its contract exactly as they would a proven function's.
- **A trusted block** goes to `trusted_block()`:
  - Its statements are walked with `trusted_` set, so `check`, `unsupported` and `no_measure` record nothing: no obligation and no fact.
  - Its `assume`s are collected instead of evaluated.
  - Afterwards the path is restored to what it was before the block, so nothing learned inside it is kept. Each local whose term changed gets a fresh variable of its type, and each `assume` is evaluated in that state and added to the path.
  - A block that always returns ends its path, unproven: a return from trusted code is trusted too.
- **What a pointer may write** (keel-trusted(7)). `writers()` is the set of functions that may run trusted code with a body, closed over calls: a trusted fn with a body, a function with a trusted block, and their callers. Each FunctionVc collects its exposed locals (`exposed()`): every root of a `&mut` place it takes, and its `&mut` parameters. `expose()` gives each a fresh value after a trusted block, before its `assume`s, and at a call of a writer, before `mut_arguments` and the `ensures`, so what the callee promises of its own `&mut` arguments still holds. A verified writer's body may still be expanded: its trusted calls and blocks expose the caller's locals as they run. A trusted fn is never expanded, since lowering never makes it transparent. std's bodyless trusted fns are not writers (BUG-0051).
- **Pointers** are opaque integers in the logic (`sort_of`): equal or not, nothing more.

## 27. As built: inline assembly (KEEL-082)

`asm_expr()` evaluates an asm's ins and writes each out or inout place a fresh value. Since an asm is trusted-only, the enclosing trusted block's rule makes everything else it wrote unknown, including the exposed locals (section 26), and a trusted fn's body is not proven at all.

## 28. As built: the freestanding runtime, checked with CBMC (KEEL-084)

Keel's proofs stop at the generated C; the runtime it is linked with is C as well. The freestanding runtime, `rt/keel_rt_free.c`, is bounded-model-checked with CBMC (RT-001, RT-002, level Bounded):
- `tests/cbmc/mem.c` states `memcpy`, `memmove` (every overlap), `memset` and `memcmp` as assertions over every length up to 6 and every content;
- `tests/cbmc/panic.c` checks that every panic entry calls the hook once with its strings and never returns, and that a panic inside the handler halts.
Bounds, pointer, overflow and unwinding assertions are all on. `cbmc/rt-must_fail.ktest` plants a bug per harness that must be found. The bound is the gap. These loops treat every index alike, which is why lengths up to 6 are taken to cover them; that is an argument, not part of what CBMC checks.

## 29. As built: bit-vector proofs (KEEL-088)

A `@bitvector` function (`hir::Function::bitvector`) is proven with `bv_` set in `FunctionVc`. Its machine integers are bit-vectors of their type's width: `sort_of` gives `Sort::Bv`, `fresh` makes `bv_var`s, and `range` adds no facts, since a bit-vector is in its type's range by construction.

`bv_expr` takes literals, unary and binary operators and casts; the rest of the generator, its statements, loops, calls and joins, is shared.
- **An `int`** is a bit-vector of the width its interval needs (`ival`, `rep_of`). The interval is computed over the HIR from the types and literals it is built of, through `+ - * / %`, the bit operators, `if`, casts, `int` locals (recorded at their `let`) and expanded spec calls. Unsigned when it cannot be negative, two's complement otherwise.
- **Each operator works in `common`**, a width holding its operands and its exact result, so a contract's mathematical arithmetic stays exact. An exec operator's result is the low bits (`fit`), and V0003, V0009, V0010 and V0015 are checked in the wide width (`within`).
- **Comparisons, division and right shifts** are signed exactly when an operand or the result can be negative.
- **Calls** convert each argument to its parameter's representation (`bv_bind`) and read the callee's contract in bit-vectors. A spec call is its body, since no uninterpreted function takes bit-vectors; a recursive or hidden one runs out and is V0011.
- **Loop and recursion measures** compare as their type is held (`bv_below`, `bv_lex_below`).
- **V0011, never skipped:** a quantifier, an array, a struct, a sequence, or an unbounded or too-wide `int` (`bv_unsupported`).

Callers are unchanged: they read a `@bitvector` function's contract in the usual encoding, where a bit operator is still only a value of its type.

**Tests:**
- `proofs/must_pass/bitvector.kl`: popcount at 32 and 64 bits, alignment, flags, a branch-free `abs`, a bit-clearing loop, a ghost `int`, and callers.
- `proofs/must_fail/bitvector.kl`: every obligation, and each V0011.
- `proofs/bitvector-default.ktest`: the same file fails without `@bitvector`.
- `proofs/bitvector-counterexample.ktest`: signed values.
- Law SMT-005.

## 30. As built: const parameters (KEEL-125)

A const parameter needs nothing of the VC, because the VC sees only instances: in each, `N` is a `usize` literal and every array length is a number (architecture 05 section 7n). Three things changed so that the instance's terms reach it:

- **Field and payload types** come from `TypeTable::substituted`, at any depth, so `[u8; N]` in `Buf<64>` is `[u8; 64]` with its length. `field_type` and `payload_type` used to replace only a top-level parameter.
- **A generic struct's invariant** is its instance's (`Adt::instance_invariants`, BUG-0054). The generic one named the generic type's field accessors (`%W<T>.len`), so it could never prove and assumed nothing about the instance's fields.
- **What holds at one length may fail at another.** Each instance's obligations are its own, so `invariant len <= N` built with `len: 5` fails in `B<3>` and proves in `B<8>` (`proofs/must_fail/const-generics.kl`).

## 31. As built: strings (KEEL-093)

A `str` is verified as its bytes, with one fact more, UTF-8 validity (std.str(3) WHAT THE PROVER KNOWS).

- **The model.** A `str` is a sequence handle like a slice's: `%len` and `%at` over `u8` elements. The HIR's `str` type has no element parameter, so `elem_of` gives `u8` for it (`seq_type` now accepts `str`).
- **Literals.** A string literal is a fresh handle with its length and every byte as facts.
- **Validity.** Every `str` handle gets two facts:
  - one that needs no quantifier: it is empty, or its first byte is not a continuation byte, so 0 is always a boundary;
  - when std.str is in the program, `utf8(h)`, the application of std.str's own spec fn.

  Outside std.str, `utf8` is opaque, as another module's spec fn is, so the fact costs nothing until a proof unfolds it. Inside std.str it is transparent: `assert utf8(seq.of(s))` unfolds it, and std.str's lemmas reason from the definition. There is one definition of UTF-8, the Keel one, and the verifier only states that it holds.
- **`is_boundary` means what V0016 proves.** For every `str` handle there is one more fact: `forall k: is_boundary(h, k) == boundary(h, k)`, triggered only by an application of `is_boundary`, where `boundary` is the verifier's own test (`k` is the end, or a byte that is not a continuation byte). So a user's invariant `is_boundary(s, i)` justifies `s[0..i]`, with no `reveal`.
- **Slicing.** In code, `s[i..j]` makes V0004 for its bounds and V0016 (`Kind::Boundary`) for both ends being boundaries. The slice is a fresh handle with its own validity facts. Its length and bytes are facts only where the ends are in bounds and at boundaries. So a spec's slice inside a character is some `str` nobody knows, as an index out of bounds is some value, and contradicts nothing.
- **Why a slice may be assumed valid.** std.str's `sliced` lemma proves that a slice of valid UTF-8 between two boundaries is valid UTF-8 (`tests/proofs/must_pass/str.kl` uses it).
- **std.str itself** is proven Keel, apart from two trusted views whose C the backend writes (`str_builtin`): `bytes` and `unchecked`. `unchecked` requires `utf8` of its bytes, which every caller proves: `from_utf8` by its check, `StrBuf` by its struct invariant.
  - Validity is recursive (`valid_from`: a whole character, then valid from after it), so the checker in `from_utf8` follows the definition one character per iteration.
  - `at_lead`, proven by induction, gives the local fact that most proofs need: a byte that is not a continuation byte begins a whole character, and the next boundary follows it.
- **Counterexamples** show a `str` as a literal: `"\x80="`.
- **Elsewhere in the compiler:**
  - **Types.** `s[i..j]` on a `str` is a `str`. `seq.of(s)` is its bytes. `use std.str` imports a module called `str`, so in a type position `str` stays the type.
  - **Ownership.** A `str` is a reference, so a slice of one borrows what it points at, and a reborrow through a local that borrows only from the first reference parameter may be returned (O0006).
  - **C backend.** `--paranoid` checks the boundaries at run time (`string slice inside a character`).
