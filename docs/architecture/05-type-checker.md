---
title: Type Checker and HIR
section: architecture
summary: Bidirectional local type inference, exec/ghost/spec modes, refinement types, generics, and lowering to HIR.
---

# Type Checker and HIR

**Input:** resolved AST. **Output:** HIR, where every expression has a `TypeId` and a `Mode`, plus diagnostics.

## 1. Types

```mermaid
classDiagram
    class Type {
        <<variant>>
    }
    class Int {
        +IntKind kind
    }
    class MathInt {
        +MathKind kind
        +spec_only
    }
    class Bool
    class Never
    class Unit
    class Array {
        +TypeId elem
        +uint64 len
    }
    class Slice {
        +TypeId elem
    }
    class Ref {
        +TypeId to
        +bool mut
    }
    class RawPtr {
        +TypeId to
        +trusted_only
    }
    class Adt {
        +DefId def
        +vector~TypeId~ args
    }
    class Refined {
        +TypeId base
        +ExprId pred
    }
    class SpecColl {
        +CollKind kind
        +spec_only
    }
    class Param {
        +DefId generic
    }
    Type <|-- Int
    Type <|-- MathInt
    Type <|-- Bool
    Type <|-- Never
    Type <|-- Unit
    Type <|-- Array
    Type <|-- Slice
    Type <|-- Ref
    Type <|-- RawPtr
    Type <|-- Adt
    Type <|-- Refined
    Type <|-- SpecColl
    Type <|-- Param
```

`IntKind` is one of `i8 … i64, u8 … u64, isize, usize`. `MathKind` is `int` or `nat`. `CollKind` is `seq<T>`, `set<T>` or `map<K,V>`.

Types are **hash-consed** in a `TypeTable`, so `TypeId` equality is type equality.

**As built (KEEL-026):** `Adt` is a struct or enum `def` with its type arguments, and only the prelude's `Option` and `Result` take any in W3. `Refined` is an alias `def` over its base. `Param` is a generic parameter, which appears only in an ADT's description (Option's payload is `Param 0`) and is replaced per instance by `TypeTable::substitute`. There is no `RawPtr` or `SpecColl` yet.

## 2. Inference: bidirectional and local

- Function signatures are always fully annotated. Inside bodies, `let` types are inferred.
- `check(expr, expected)` pushes the expected type down. `infer(expr)` pulls a type up. Integer literals take the expected type, or default to `i32` when unconstrained (the same rule as Rust).
- No global inference and no inference across functions. Error messages stay local and the checker stays simple (P3).
- **No implicit conversions.** `u8` to `u32` needs `as`. Widening `as` is always proven safe. Narrowing `as` creates a proof obligation that the value fits (`V0010`).

**As built (KEEL-021, `keel/types.h`):**

- **TypeTable** hash-conses `Type { kind, int_kind, nat, params, ret }`, so `TypeId` equality is type equality.
- **Typing** gives every reached expression a TypeId (the type *found*, not the one expected), and every typed definition one.
- **Flexible expressions.** An expression made only of unsuffixed literals (`0`, `(1 + 2)`, `{ 0 }`, `if c { 0 } else { 1 }`) takes its type from whatever it meets. Wherever two sides must agree (operands, `if` branches, chain operands), the flexible side is checked against the other. So `1 + x` and `if c { 0 } else { n }` need no annotation, and the rule stays local.
- **Spec contexts** (contracts, loop clauses, invariants, `where`, laws, spec fn and lemma bodies, `ghost let`) treat all integer types as compatible, and arithmetic there gives `int` (keel-arith(7)). That is all KEEL-021 does with modes; the flow rules (T0010, T0012) are KEEL-022.
- **Two lenient types.** `Error` means "already reported", and **Opaque** means "typed by a later ticket": imports (KEEL-025), `?` (KEEL-027), and traits and `seq`/`set`/`map` (W4, KEEL-096). Both are compatible with everything, so neither produces a second message or a false one. Opaque subexpressions are still walked, so mistakes inside them are found.
- **One mistake, one message** beyond cascades:
  - a branch that does not fit poisons its `if`;
  - a `then` branch that does not fit the expected type stops the `else` from being checked against it;
  - a literal-only expression checked against a non-integer is reported once, not once per literal;
  - a suffixed literal the lexer already rejected (L0004) is not reported again.
- **Laws:** TC-001 (a well-typed generated program checks clean, with the declared body type) and TC-002 (one wrong-typed leaf gives exactly one T0001), on programs from `tests/harness/typed_gen.h`.

## 3. Modes: exec, ghost and spec

Every HIR node has a mode. This is how Keel keeps proof code from affecting the compiled program.

```mermaid
flowchart LR
    exec["exec: compiled, machine integers"] -->|"may flow into"| ghost["ghost: proof-only variables and lemma calls"]
    ghost -->|"may flow into"| spec["spec: contracts, laws, spec fn"]
    exec -->|"may flow into"| spec
    spec -.->|"FORBIDDEN"| exec
    ghost -.->|"FORBIDDEN"| exec
```

| Context | Mode | Integer arithmetic |
|---|---|---|
| Normal function body | exec | **Machine.** Overflow is a proof obligation. `+%` wraps. |
| `ghost let`, `lemma` body, `law` proof | ghost | Mathematical (`int`) |
| `requires`, `ensures`, `invariant`, `decreases`, `spec fn`, `law` claim | spec | **Mathematical.** `a + b` never overflows. |

So `requires a + b <= u32.MAX` means what it says: the mathematical sum fits. Exec code may *call* a `spec fn` only inside a contract or ghost code. That is checked here and reported as `T0010`.

**Pure exec functions** (no `&mut` parameters, not trusted, no I/O effects) can also be used in specs. Their contract stands in for their meaning.

**As built (KEEL-022, `src/modes.cpp`):** a pass after type checking records a `Mode` for every expression in `Typing::modes`. An expression's mode is the highest of three: its context's (the table above, plus `assert`, a struct's `invariant`, a type alias's `where`, and a lemma call written as a statement, which is ghost), its own (a ghost or spec variable, a `spec fn`, a lemma, a law, `forall`/`exists`, `old`, `result`, `==>`, `<==>`), and its children's.

- **T0010:** in exec context, the innermost expression whose own mode is not exec is reported once, then counts as exec, so its parents add nothing.
- **T0012:** a spec-only type (`int`, `nat`, `seq`, `set`, `map`) in a compiled position: an exec function's parameter or return type, a struct field, a `let`/`var` annotation, or a cast.

`mode_violations()` is the validator for TY-001. It is a separate walk that finds every exec expression with a non-exec child, and the law requires each one to carry a T0010 at exactly that child. KEEL-023 moves the same check onto HIR.

## 4. Refinement types

```keel
type Port = u16 where self >= 1024
type Index<N: usize> = usize where self < N
```

A refinement type is the base type plus a predicate. The checker treats `Port` as `u16` for operations. The VC generator **assumes** the predicate when a value of type `Port` is read and **requires** it when one is written (assignment, argument passing, return). Struct `invariant` clauses work the same way, on the whole struct.

**As built (KEEL-026):**
- **Declarations keep refinements; values do not.** A parameter, local, field or return of type `Port` is recorded as `Refined`. Every expression's type is recorded with refinements stripped at any depth (`TypeTable::strip_refinements`), and `compatible` compares stripped types, so `Port` and `u16` mix as keel-types(7) says.
- **The HIR carries no refinements yet.** Lowering strips them from every type it writes. Any function whose signature or locals used one goes on `hir::Module::deferred` ("refinement types are proved from KEEL-040"), which `keel prove` reports as V0011, so nothing is assumed unproved. KEEL-040 replaces that entry with the real assume and require points.
- **Aliases** are resolved on first use and memoized. A cycle (`type A = A`) is T0001 once; an alias without `where` is its type.

## 5. Generics and traits

- **Monomorphization.** Each instantiation is checked once generically, then copied per concrete type before codegen. There are no vtables in v1.
- Traits are small interfaces with optional contracts on their methods:

```keel
trait Ord {
    fn cmp(&self, other: &Self) -> Ordering
    law antisym(a: Self, b: Self): a.cmp(&b) == Less <==> b.cmp(&a) == Greater
}
```

An `impl Ord for T` must prove the trait's laws for `T`. Generic code may then rely on them. This is where laws become a composable library feature.

## 6. HIR

HIR is the AST after:

- names are replaced by `DefId`s,
- every expression has a `TypeId` and a `Mode`,
- `for i in a..b` is desugared into `while`, with an automatic invariant and `decreases b - i` (as built: below),
- compound assignment `x += e` becomes `x = x + e`,
- method calls become plain calls with an explicit receiver,
- chained comparisons become `&&` trees with each shared operand bound once.

**As built (KEEL-023, `keel/hir.h`):**

- **The tree.** Every `hir::Expr` carries a TypeId, a Mode, a span and its AST origin. Locals are `LocalId`s, so lowering can add temporaries; items are DefIds. Statements carry a mode too, which marks a lemma called as a statement as ghost. Nodes live in deques owned by the `hir::Module`, which also owns the `TypeTable`: the type representation moved from keel_types into keel_hir, and `DefId` into support, so the layering (hir → ast) holds.
- **The desugarings done so far:**
  - `x op= e` becomes `x = x op e`;
  - a chain becomes `{ let t = b; a < t && t <= c }`;
  - `T.MIN` and `T.MAX` become their values;
  - parentheses vanish, and a negated literal is one literal.
- **Arrays, slices, references and ranges (KEEL-024)** are real nodes: `Index` (an element, or a slice when the index is a range), `Array`, `Repeat` (its count in `value`), `Len`, `Unary` for `&`, `&mut` and `*`, and `Binary` for `..` and `..=` with the type `Range<T>`. An assignment's place may be a local, an element or a `*p`; for `p op= v` the read and the write share the one place node, so it is evaluated once.
- **`for` (KEEL-024)** becomes a block:

  ```text
  { let start = a; let end = b; var i = start
    while i < end                                    // i <= end for a..=b
        invariant i == start || (start <= i && i <= end)   // after the loop: i == end, or start
        invariant <the user's>
        decreases end - i                            // an int; only if the user gave none
    { body }
    step { i = i + 1 }                               // a..=b: { if i == end { break }; i = i + 1 }
  }
  ```

  The bounds are evaluated once. The step is a field of the `while` statement, run after the body and after `continue`, so `continue` cannot skip it. An inclusive loop breaks at its last value before stepping, so `0u8..=255` ends instead of overflowing; the invariant's implication keeps it true for an empty range like `5..3`.
- **Not lowered yet** (kept as Opaque nodes that hold their AST): `?` (KEEL-027). Laws and test blocks were `deferred` items until KEEL-041 and KEEL-060 lowered them: a law is a ghost function, a test block an exec function with a `test_name` and no name (07 §19).
- **Structs, enums and `match` (KEEL-026)** are real nodes:
  - `StructLit` holds the values in field order.
  - `Field` reads field number `value` of a struct, or of a reference to one.
  - `Variant` holds variant number `value` and its payload.
  - `Match` holds the subject and `arms`, each a `Pattern` tree (`Wildcard`, `Binding`, `Literal`, `Range`, `Variant`, `Struct`), a guard and a body.
  - A method call `r.m(a)` is a `Call` of the method's item with the receiver first, borrowed (`&r`, `&mut r`) or dereferenced to what the method takes; `Ring.new` is an `Item`.
  - `hir::Module::adts` describes every struct and enum, the prelude's too, so the validator, the VC and the backend need no AST. The validator checks each node against it, including generic payloads by instance (`Some(x)` of `Option<u8>` holds a `u8`).
- **The validator** (`hir::validate`) knows nothing of the checker. From the HIR alone it re-derives:
  - every expression is typed, and none has the error type;
  - operand, branch, argument and return types agree, with spec integers compatible;
    - literals fit their types;
  - an element has its array's or slice's element type, an index is a `usize` or a range, an array literal's length is its element count, a reference's type matches what it refers to, and the two coercions (`&[T; n]` as `&[T]`, `&mut T` as `&T`) are the only conversions;
  - assignments go to `var`s, to elements of `var` arrays, or through `&mut`;
  - a ghost statement is a call;
  - an exec expression has only exec parts.

    `keel check` (and the test tool `checkdump`) lowers and validates every program that checks without errors; a validator failure is an internal compiler error, exit 3. `keel check --dump-hir` prints the HIR. The smoke test `hir_validates_every_accepted_input` runs it over every example, fuzz seed and regress input, and law HIR-001 runs it on generated programs, requiring that W1 programs lower with no Opaque node.

## 7. Diagnostics (selection)

`T0001` mismatch, `T0002` wrong argument count, `T0003` not callable, `T0004` unknown field, `T0005` non-exhaustive match, `T0010` spec/ghost value used in exec code, `T0011` raw pointer outside trusted, `T0012` math type (`int`) in exec code, `T0020` trait law not provided.

## 7a. As built: data types (KEEL-026, `src/types.cpp`, `src/exhaust.cpp`)

- **Three passes over items.**
  - Pass 0 declares every struct and enum, and the prelude's enums: Option (one parameter), Result (two) and Ordering, found in the resolver's table by their variants' parent. So any signature can name any type.
  - Pass 1 lowers signatures, fields, payloads, aliases and methods (an `impl` for a struct or enum of the module; `impl Trait for` is T0001 until W4). Then it rejects a type that holds itself by value (T0001, "contains itself").
  - Pass 2 checks bodies.
- **A method's type** has `self` first (`T`, `&T` or `&mut T`). `r.m(a)` is checked as that function without its first parameter. A `&mut self` call needs `r` to be a place that may change, by the same rule as an assignment (`immutable()`: a `var`, or through `&mut`; a temporary may). That rule also closes BUG-0031: an element of a `let` array reached the HIR validator.
- **Variants.** A bare variant (`Empty`, `Circle(r)`) is decided by the expected type, as keel-modules(7) says. A generic enum's arguments come from the expected type when it is that enum, else from the payload (`Some(7u8)`). What neither gives is T0001.
- **`==` in executable code** is refused on structs and on enums holding them (`comparable()`). Contracts compare anything.
- **`match`.** Patterns are typed against the subject (references stripped) and turned into `exhaust::Pat`s; arms are unified as `if` branches. Exhaustiveness and W0004 are usefulness over a pattern matrix (Maranget 2007):
  - Integer columns are split at every boundary their ranges use, so `0..128` and `128..=255` cover a `u8` exactly.
  - A `str` or array column has infinitely many values: only `_` covers it.
  - Constructors without values (an enum with no variants) need no arm.
  - Guarded arms, and patterns that were already reported, do not count.
  - The witness in T0005 is a pattern (`Read(0)`, `Pair { a: false, b: false }`).
  - Laws EXH-001 and EXH-002 check both answers against brute-force enumeration.
- **Predicates for the prover (KEEL-040, `src/lower.cpp`).** A struct's `invariant` and a refinement's `where` are lowered once each to a `hir::Predicate`, a spec-mode body over a `self` local of the struct (or the alias's base) type: `Adt::invariant` and `Module::refinements`. Each field, local, parameter and return type remembers its top-level refinement (`refinement`, `ret_refinement`), so the VC knows where a `where` must be proven and where it may be assumed (verification §14). A refinement nested inside another type (`[Port; 4]`) is still deferred.

## 7e. As built: traits (KEEL-028, `src/types.cpp`, `src/lower.cpp`)

- **Syntax.** `trait Name { fn ...; law ... }` (`ast::TraitItem`). A trait's `fn` has no body (`trait_depth_` in the parser); its contracts and laws are its rule. `Self` is a type only in a trait (`param(0)`) or an impl (the impl's type, `DefKind::SelfType`); elsewhere it is N0001.
- **Declaring.** `trait_signatures` runs before every other signature, so bounds and impls can name traits declared later. Generic traits, default bodies, method type parameters, a method without `self` and members that are neither `fn` nor `law` are T0001 until their tickets.
  - std.core's pub `Eq`, `Ord` and `Drop` replace the universe's built-in names, so a bound `T: Ord` and `impl Ord for X` mean the same def. `Copy` stays built in and structural; `Hash` and `Default` are names that say when they come.
- **Impls** (`trait_impl`, `impl_method`), each wrong one T0001 at its type and skipped: of a trait, for a non-generic struct or enum, an integer type or `bool`; in the module of the trait or of the type (the orphan rule); once per (trait, type). Each method of the trait exactly once, with the trait's signature at `Self` := the type, and no contract but `decreases` (it has the trait's). An extra method is T0004. `ord_needs_eq` runs after all impls.
  - `Typing::impls` keeps them; `impl_of(trait, type)` strips refinements. Methods of trait impls are visible wherever the trait is (`trait_methods_`).
- **Bounds.** A bound is any trait (`Bounds::traits`; `Ord` adds `Eq`). `x.m()` on a `T` finds `m` in the traits of `T`'s bounds (`param_method`, T0004 otherwise). A type argument meets a user trait by having its impl (`unmet`).
- **Operators.** In compiled code, `==` and `!=` on a type with `impl Eq` (or a `T: Eq`) are `eq(&a, &b)` and `!eq(&a, &b)`; `<`, `<=`, `>`, `>=` with `impl Ord` are `cmp(&a, &b)` compared with `Less` or `Greater` (`Typing::trait_ops`, lowered by `trait_op`). Integers and `bool` stay native: std's impls agree with them, and their laws are proven. In contracts `==` is identity.
- **Lowering.** User impls are lowered always; std's when used: a method call, an operator, or an instance whose type argument meets a bound by a std impl (`use_impl`, drained with the instances). An impl's method gets its trait's contracts with the trait's parameters mapped to its own (`trait_fn_`, `trait_self_`). Each law of the trait becomes, per impl, a spec `Function` with `trait_law` = `Trait.law` and `instance` = `<Type>`, at the impl's type (architecture 07 section 22). `Function::owner` is the impl's type, for C names (BUG-0040).

## 7f. As built: std's built-in types (KEEL-074)

- **`trusted`** prefixes `fn`, `spec fn` and `struct` (`Item::is_trusted`). A trusted function may have no body. In W4 both forms are std's alone, a trusted function there has no body, and elsewhere `trusted` is T0001 until KEEL-080 (`trusted_fn`, `builtin_of`).
- **Built-in types.** A `trusted struct` is std.vec's `Vec` or std.box's `Box` (`hir::Adt::builtin`). It has no fields and no literal (T0001), it is never Copy, and it always needs dropping (`hir::needs_drop`, `own::is_copy`). `Vec<()>` is T0001. A reference inside one is O0005, as for an array (`stored_array`).
- **Its functions** are trusted functions of its generic impl. Lowering marks them `Function::trusted`, with a null body; the VC assumes their contracts and the backend writes their C. Lowering also records each instance's model (`Module::models`): Vec<T> is seq<T>, Box<T> is T.
- **`Alloc`** is implemented only by std types (T0001 elsewhere), so in W4 every `A: Alloc` is SysAlloc.
- **Functions of a generic type through the type** (`Vec.new()`, `W.mk(1)`) take their type arguments from what is expected and from their arguments, through `instance()`, as generic functions do (BUG-0041). After a type that is already a mistake, no type argument is asked for again.

## 7g. As built: the `Int` bound (KEEL-091)

- **`Int`** is a built-in trait of std.core, like `Copy`: met structurally by the ten machine integer types (`unmet`), never by an impl. `bound()` sets `Bounds::integer` and also `copy`, `ord` and `eq`, with `Eq` and `Ord`'s traits, so their methods and laws apply. `Int` is checked first, so a missing bound names `Int`, not the `Ord` it brings.
- **In a generic body,** `int_param(t)` makes a `T: Int` an integer for `is_integer`: arithmetic, comparisons and `as` type-check as for any integer, and each instance's checks (V0003, V0010) are proven at its own width. `T.MIN` and `T.MAX` are fields of the type parameter (`param_limit`; T0004 without `Int`). Lowering, per instance, makes them that type's literals.
- **Literals.** In exec code a literal typed `T` must be 0..127, which every integer type holds (T0001 otherwise). In a contract, a literal next to a `T` is a mathematical `int`.
- **Too-large literals** of type `int` are T0001 (BUG-0044). Literals have 64-bit values in the HIR, so a larger number is written as an expression.

## 7h. As built: arrays for slice parameters (KEEL-092)

`unify()` binds a slice pattern's element from an array's (BUG-0050), so `slice.sort(&mut a)` with `a: [u32; 6]` infers `T = u32`, as the coercion at the call allows.

## 7i. As built: trusted code (KEEL-080)

- **Trusted context.** `trusted_` counts the trusted fns and `trusted { ... }` blocks being checked. `trusted_only()` reports T0011 outside them.
- **Pointer types and operations:**
  - `*T` and `*mut T` lower to `TypeKind::Ptr`, which is Copy and compared with `==`.
  - `*p` needs a Copy `T`. A write needs `*mut` (T0006 through `immutable()`, as for `&T`).
  - `pointer_cast()` allows `&x as *T`, `&mut x as *mut T`, `*mut T` to `*T`, pointer to `usize`, and `usize` to pointer. A literal cast to a pointer is a `usize`.
  - `p.add(n)` is recognised in `method_call()` and recorded in `Typing::ptr_adds`. `slice_from_raw(_mut)` is a universe built-in typed by `raw_slice()` and recorded in `Typing::raw_slices`.
- **Trusted functions.** A `trusted fn` outside std needs a body (T0001). Its body is checked in a trusted context. Lowering marks it `Function::unverified` and never transparent, so callers see only its contract.
- **`assume P`** is a spec statement, lowered to `hir::StmtKind::Assume` (ghost, erased).
- **`trusted { ... }`** lowers to an expression statement whose block is marked `Expr::trusted`, so every pass but the VC treats it as a block.

## 8. Laws

- **Preservation**: every HIR node has a type, and no exec node depends on a spec or ghost node. This is checked by a HIR validator that runs after the checker in debug builds and tests.
- **Determinism**: type IDs are assigned in a deterministic traversal order.

## 7j. As built: linkage (KEEL-081)

`body()` runs `attributes()` on every item, and `fn()` runs `extern_fn()`. The ABI types are those of `abi_type()`, and each export's C symbol goes to `Typing::exports` for lowering. 14-systems-layer.md section 6 has the rules.

## 7b. As built: seq, set and map (KEEL-096)

`seq<T>`, `set<T>` and `map<K, V>` are `TypeKind::Seq`, `Set` and `Map`.
- Their operations (std.spec(3)) are typed in `spec_index` (`s[i]`, `s[a..b]` with `int` indices, `m[k]`), `field` (`.len`, an `int`), `binary` (`s + t`), `spec_method` (`push`, `update`, `contains`, `insert`, `remove`, `subset`, `keys`) and `spec_constructor` (`seq.of(a)`; `seq.empty()`, `set.empty()` and `map.empty()`, which take their type from the expected type).
- Each operation that is not indexing, slicing or `.len` is recorded in `Typing::spec_ops` and lowered to an `ExprKind::SpecOp` node, `value` its `hir::SpecOp`.
- In specs `seq<u8>` is a `seq<int>` (`same_collection`), as `u8` is an `int`.
- The type functions are spec-only in the modes pass (T0010), and the types themselves in signatures (T0012).

## 7c. As built: std's generic code (KEEL-090)

- **Declaring.** The resolver gives `impl<T>` and `fn f<E>` their type parameters (`DefKind::TypeParam`, a scope of their own). The checker numbers them, the impl's first and then the method's own (`generic_params`), so `T` lowers to `param(i)` wherever it is written, bodies included.
- **std only (until KEEL-027).** Generic code was T0001 outside a `std.` module. Only std may write an `impl` for a prelude type (Option, Result), which still holds.
- **Checking.** A generic body is checked once, with its parameters as `Param` types: a `T` can be moved, passed and returned, and compared in contracts, never in compiled code (`comparable`).
- **Calls.** At a call, `instance()` unifies the method's `self` parameter with the receiver, and each parameter that mentions an unbound type parameter with its argument's inferred type (`ok_or(false)`: `E = bool`). It records the type arguments in `Typing::instances` and gives the call the substituted signature.
- **`==` with a variant on one side** takes the other side's type (`Ok(result) == self`), as a literal does.

## 7d. As built: generic code of your own (KEEL-027)

- **Syntax.**
  - `struct`, `enum`, `fn` and `impl` take `<T, U: Ord + Copy>`. The AST keeps the parameters as idents, with a parallel list of `TypeBound`s (parameter index, bound name).
  - A call may write `::<...>` before its arguments (`CallExpr::type_args`). The lexer has a `::` token for it.
  - `const N: usize` was P0002 until const generics (section 7n).
- **Declaring.**
  - A struct's or enum's parameters are `param(i)` in its fields and payloads (`adt_params`). Its `Adt::generics` is their count, so `Pair<u8>` is T0001 as `Option<u8, u8>` was.
  - Their bounds came with KEEL-095 (section 7o).
- **Bounds.** `Eq`, `Ord` (which implies `Eq`) and `Copy`, built in until traits (KEEL-028); any other name is T0001.
  - `generics_` keeps each generic function's bounds, its impl's first, and `bounds_` is the bounds of the body being checked.
  - `<` on a `T` needs `Ord`, and `==` in compiled code needs `Eq` (`comparable`). In contracts, `==` is always allowed.
  - Copy is not checked in the body. Ownership is checked per instance (architecture 06), so `Copy` only promises the call site.
- **Calls.** `instance()` handles methods and free functions alike. It fills the type arguments in this order: `::<...>` (the method's own), the receiver (the impl's), the expected type (`let m: Maybe<u32> = nothing()`), then the arguments that mention an unbound parameter.
  - Each argument must meet its parameter's bounds (`unmet`). A `T` passed on meets them through its own bounds.
  - `check()` now passes the expected type into calls and struct literals for this. A struct literal's arguments come from the expected type, else from its fields' values.
- **Field reads** substitute the struct's type arguments (`member_field`), and so do the HIR validator and the VC (`field_type`, as `payload_type` does for payloads). Since KEEL-125 these substitute at any depth (`TypeTable::substituted`, section 7n); they used to replace only a field whose whole type was a parameter.
- **Lowering.**
  - Free generic calls get instances as methods do (architecture 07 section 17).
  - Instantiation stops at 32 levels deep or 256 parts in the type arguments, with T0001 at the call: `f<T>` calling `f<Pair<T, T>>` would otherwise never end. The type's size is counted without printing it, since the printed name doubles per level.
  - When lowering reports such an error, the pass stops before the HIR validator.
- **`?`** (`try_expr`): on an `Option` or `Result` in a function returning the same prelude enum, with the same error type for `Result`. T0001 otherwise, and in contracts and spec code. Its type is the success payload.
  - Lowering builds `match e { Ok(v) => v, Err(x) => { return Err(x) } }` directly in HIR, with two fresh locals. So ownership, the VC and the backend see an ordinary `match` and `return`, and need nothing new.
- **Fixed on the way (BUG-0038):** a block ending in `return` that was checked against an expected type was typed as that type rather than `never`. So a `match` arm `Err(e) => { return Err(e) }` in a `let` was an internal error.

## 7k. As built: layout attributes (KEEL-083)

`read_layout()` runs beside `declare()`. `attributes()`, `repr_rules()`, `naked_fn()`, `layout_query()` and `static_assertion()` check the rest, and the flags go into each `hir::Adt` at the end of `module()`. Static assertions are evaluated after lowering (`lower.cpp` `static_assertions`). 14-systems-layer.md section 8 has the rules.

## 7l. As built: the panic handler (KEEL-084)

`attributes()` sends `@panic_handler` to `panic_handler_attr()`, which checks the function's signature from its type (`(str, str) -> ()`), that it is an exec fn that is not generic and not a method, and that it is the program's first; the flag reaches `hir::Function::panic_handler` through `Typing::placements`. 14-systems-layer.md section 9 has the rules.

## 7m. As built: registers and generic layout queries (KEEL-085)

`builtin_of` makes std.mmio's `Reg` a built-in type. `adt_type` refuses one of anything but `u8`, `u16`, `u32` or `u64`, except std.mmio's own type parameter (`std_param`), and `c_layout` counts `Reg<u8..u64>` as C-layout. `size_of` and `align_of` of a type that mentions a type parameter are recorded without the C-layout check (`has_param`); lowering checks each instance (14-systems-layer.md section 10).

## 7n. As built: const parameters (KEEL-125)

keel-generics(7) Const parameters has the rules. Here, how they are carried.

- **A length is a type.** `TypeKind::Const` is the number `len` as a type: a const argument (`Buf<64>`'s argument is `Const(64)`) and every array's length. An array's `params[1]` is its length: a `Const`, or inside a generic the const parameter's `Param`. `TypeTable::intern` sets the array's `len` from it, and to 0 for a parameter. So `array(u8, 4)` and `array_of(u8, constant(4))` are one type, and substituting `Const(4)` for `N` in `[u8; N]` gives that type with no special case.
- **One list of parameters.** A const parameter is a parameter like a type parameter, at its place in the generic's list: the AST keeps it in `type_params`, with `const_params` naming which (and their written types). So instance arguments, `unify`, `substitute` and instance keys all work unchanged. `Bounds::is_const` marks it, and `const_slots_` says which parameters in scope are lengths while a signature or a body is checked. `adt_consts_` holds each struct's and enum's, from `declare()`, before any signature names it.
- **Resolving and typing.** The resolver defines a const parameter as `DefKind::ConstParam`, so `N` resolves as a value and as an array length. As a value it is a `usize`, in every mode. `length()` replaces `const_len()`: a literal or a `const` gives a `Const`, a const parameter its `Param`, and anything else (`N + 1`) is T0001.
- **Arguments.** `lower_arg()` lowers a type argument. A number (`ast::ConstArgType`, parsed by `type_arg()`), a `usize` `const` or a const parameter gives a length, and anything else a type. `argument_kind()` refuses a type where a const parameter is and a length where a type parameter is, in `adt_type`, in `written_args` and for what inference found. A struct type with a wrong argument is an error as a whole, so nothing reports `[u8; {error}]` after it.
- **Inference** needs nothing new: `unify` meets `[T; N]` against `[u32; 3]` and binds `N` to `Const(3)`.
- **Lowering.** An instance's `N` lowers to its number, a `usize` literal (`const_param`). Instance labels print the `Const`: `first<3>`, `Buf<64>`. cgen spells it in C names: `Buf_64`.
- **Instance types at any depth.** A pass after lowering reads the type table and cannot intern, but a field's type in an instance is a nested substitution (`[u8; N]` in `Buf<64>`). So lowering ends with `hir::close_instances`, which interns each field and payload type of every ADT instance in the table, and `TypeTable::substituted` looks the substitution up without interning. The VC and cgen use it.
- **Invariants per instance (BUG-0054).** A generic struct's invariant is lowered again for each instance in the table (`instance_invariants`), with the instance's arguments in place, into `Adt::instance_invariants`, and the VC's `invariant_of` uses the instance's. The one lowered generically asked about `W<T>`'s field accessors, never the instance's. The HIR validator checks each instance invariant's `self` is its instance, and erase drops them as it does the invariant.
- **Names of parameters** are part of a `Param`'s interning key, so `[u8; N]` is not printed `[u8; T]` after the prelude's `T` interned index 0 first. Substitution still reads only the index.

## 7o. As built: bounds on a struct's or enum's parameters (KEEL-095)

- **Declaring.** `adt_params` keeps each struct's and enum's bounds, from the same `generic_params` functions use (`adt_bounds_`), and its parameters' names for messages.
- **Checking late.** A type argument can be checked only once every struct's bounds are known, and only in the bounds of the generic it was written in: `Keyed<K>` inside `impl<K: Hash> Keyed<K>` is fine, `Keyed<T>` in `fn f<T>` is not. So each argument is recorded as a `PendingBound` with the bounds in force (`bounds_`, now also set while an impl's header and a function's signature are lowered). `adt_bounds_met` checks them all after the signatures, and again after the bodies. This covers:
  - written types (`lower`);
  - the instances that struct literals and enum constructors build (`bounded`).

  A miss is T0001: "`bool` is not `Hash`, which `Keyed`'s `K` needs".
- **The invariant** is checked with the struct's bounds as `bounds_`, so it may call a bound's methods (`param_method`).
- **Lowering.** The struct's own generic invariant is lowered once with its parameters in place (and once per instance, section 7n). A bound's method called on a `T` there has no impl to call. Its callee then gets the trait's signature with `Self` replaced by the receiver's type, so the HIR validator sees `&K`, not `&Self`.
- **Tests:** `regress/types/T0001-struct-bound.kl` (fields, signatures, an unbounded generic, a bounded impl, bodies, literals and constructors); `proofs/must_pass/struct-bound.kl` and `proofs/must_fail/V0012-struct-bound.kl` (an invariant that calls the bound's method, kept and broken).
