---
title: Ownership
section: architecture
summary: Moves, second-class borrows, drop, and why ownership is what makes Keel's proofs cheap.
---

# Ownership

**Input:** HIR. **Output:** move and borrow facts, drop points, and `O`-diagnostics. Runs on **KIR**, a control-flow graph lowered from HIR for each function.

## 1. The rules (also in `keel-ownership(7)`)

1. Every value has exactly one owner. Assignment and passing by value **move**, unless the type is `Copy` (integers, bools, and arrays or structs of `Copy` types annotated `@copy`).
2. `&T` is a shared, read-only borrow. `&mut T` is an exclusive borrow. While a `&mut` borrow is live, nothing else can reach that value.
3. **References are second-class.** They may be parameters, locals, temporaries and return values. They may **not** be fields of user-declared structs or enums, array elements, or globals. Any type containing a reference (`str`, `Option<&T>`) is second-class as well.
4. A returned reference always borrows from the **first** reference parameter (`self` for methods): the first-source rule. Returning a reference derived from any other source is `O0006`.
5. Values are dropped at the end of their owner's scope, in reverse declaration order. Types that own resources implement `Drop`.

Rules 3 and 4 remove the need for lifetime annotations completely. A second-class type can be built, returned and matched on, but never stored. The trade-off is that structures holding references (iterators over borrowed data, for example) are written with indices or with owned handles instead. ADR-0004 records the reasoning.

## 2. Value states

```mermaid
stateDiagram-v2
    [*] --> Uninit: let x: T (no init)
    [*] --> Owned: let x = e
    Uninit --> Owned: assign
    Owned --> SharedBorrowed: &x taken
    SharedBorrowed --> SharedBorrowed: another &x
    SharedBorrowed --> Owned: last & dies
    Owned --> MutBorrowed: &mut x taken
    MutBorrowed --> Owned: &mut dies
    Owned --> Moved: move x
    Moved --> Owned: re-assign
    Owned --> Dropped: scope end
    Moved --> [*]: no drop
    Dropped --> [*]
```

Errors are illegal transitions: use while `Moved` (`O0001`), `&mut` while `SharedBorrowed` (`O0002`), any use while `MutBorrowed` except through the borrow (`O0003`), move while borrowed (`O0004`).

## 3. Analysis

```mermaid
flowchart LR
    H["HIR fn"] --> K["lower to KIR: blocks, places, statements"]
    K --> L["liveness of borrows (backward dataflow)"]
    K --> M["init / move state (forward dataflow)"]
    L --> C["conflict check at each statement"]
    M --> C
    C --> D["drop elaboration: insert drops, drop flags if needed"]
    D --> F["facts for VC gen and codegen"]
```

- **Places** are a local plus a projection path (`r.buf[i]`). Borrows of disjoint fields (`&mut r.head` and `&mut r.len`) do not conflict. Borrows of array elements with dynamic indices conflict with the whole array, which is conservative and simple.
- Borrows are non-lexical: a borrow ends at its last use, not at the end of the block.
- Because references never escape into data structures, the analysis is **intraprocedural**. Each function is checked against callee signatures only.

## 4. Why this makes proofs cheap

With no shared mutable aliasing, the VC generator models memory as **plain values**:

| Source | Logic model |
|---|---|
| `x: T` | an SMT value of sort `T` |
| `p: &T` | the value `*p`, unchanged for the whole call |
| `p: &mut T` | two values: `*p` at entry (`old(*p)`) and `*p` at exit |
| call `f(&mut a)` | `a` is replaced by a fresh value constrained by `f`'s `ensures` |

There is no heap, no separation logic and no frame conditions. **`&mut` is the frame**: anything not passed as `&mut` cannot change. Keel's whole verification design rests on this. ADR-0004 records it.

## 5. Heap

Heap memory is only reachable through owning types (`Box<T>`, `Vec<T>`) created with an explicit allocator capability. These types are `trusted` internally, and their contracts present them to the prover as values (`Vec<T>` is modelled as `seq<T>`). The unsafe pointer work is in about 300 audited lines of std.

## 6. Laws

- **Soundness invariant**: after ownership checking succeeds, no two live places that alias contain a `&mut` path. This is checked in debug builds by an independent validator over KIR.
- **Drop exactly once**: each owned value is dropped exactly once on every path, or moved. This is a property test over generated programs.

## 7. As built: KIR (KEEL-070)

`keel_own` (`own.h`) lowers each exec function of a module that type-checked to a `Body`: its locals and basic blocks. `--dump-kir` prints them (keel-check(1)).

- **Locals.** `_0` is the return value, `_1`..`_n` the parameters, then the named locals as they appear and the temporaries lowering makes.
- **Places** are a local and projections: `Deref`, `Field i`, `Index _k` (any element, so the whole sequence for the checker), and `VariantField i of variant v` (a payload, read only after a `Matches` test said which variant it is). Each projection carries its result type, so later passes never re-derive types, generic payloads included.
- **Statements:**
  - `Assign place = rvalue`, where an rvalue is a use, unary, binary, cast, `&`/`&mut` of a place, a slicing (a fat reference), `.len`, an aggregate (struct, variant, array), a repeat, or a pattern test `matches(place, pattern)`;
  - `Call`;
  - `StorageLive` and `StorageDead` of a named local.
  An operand is a place read, a constant, or a callee. Whether a read copies or moves is decided by the move analysis (KEEL-071), not by lowering.
- **Terminators:** goto, branch on an operand, return, unreachable.

**Lowering.**

- Every part of an expression that is not already a place goes into a temporary, left to right, so each statement reads places and constants only.
- `if`, `&&`, `||`, `match` and `while` become branches.
- A `for` keeps its step block, which `continue` goes through.
- `p op= v` computes its place once, as in HIR.
- A call of type `never` ends its block in `unreachable`, as does the path past a `match`'s last arm.
- Asserts, ghost lets, lemma calls and contracts are left out: they never run, so they neither move nor borrow.
- Blocks that no jump reaches are dropped, so dead code is not checked.
- A construct HIR still keeps opaque (`?`, KEEL-027) is an `Opaque` rvalue. A program with one does not prove (V0011), so it never builds.

**Storage.** A `let` starts its local's storage. Every way out of a block (its end, `break`, `continue`, `return`, a guard that fails) ends the storage of the named locals the scopes it leaves declared, innermost first. A block's value that is one of its own locals is copied to a temporary before they end. The validator checks that storage balances (the same locals live wherever paths join, none live at a return), which drop elaboration (KEEL-073) depends on.

**Laws.** KIR-001: every accepted generated program lowers to KIR the validator accepts, one body per exec function. `regress/kir/all.ktest` lowers all 94 checking programs of the examples and corpora.

## 8. As built: moves (KEEL-071)

`keel check` runs the ownership pass after lowering (`Stage::Own`): KIR, its validator, then `check_moves` (`moves.cpp`). A program with an O error is not proven.

**Copy is structural** (keel-types(7) COPY AND MOVE; the project lead's choice over an opt-in `@copy`):

- Copy: integers, `bool`, `()`, `&T`, `str`, arrays of Copy, and structs and enums whose fields and payloads are all Copy, with a prelude instance's payload `T` substituted.
- Not Copy: `&mut T` and a generic parameter (until bounds, KEEL-027). Owning types (Box, Vec, KEEL-074) will be the first non-Copy data.

**Which reads move.** An operand of a non-Copy type moves when it is:

- the value of an assignment (`let`, `=`, a return into `_0`, a pattern binding);
- an element of an aggregate or a repeat;
- a call argument, except a place of reference type, which is lent again (an implicit reborrow, so `f(r); f(r)` is fine).

Operands of unary, binary and cast operations, branch conditions, and the places of `&`, `&mut`, slicing, `.len` and `matches` are read, never moved.

**Move paths** are a local and its field and payload steps, cut at the first deref or index. A move of a place that goes through one is O0007 instead: nothing may be moved out from behind a reference or out of an element.

**The dataflow** is forward and "may": the paths that may have moved, each with the span of its first move, joined by union. It runs quietly to a fixpoint, then once more to report.

- A use of a place overlapping a moved path (either one a prefix of the other) is O0001, with the move's span as a second label. When the move is the use itself, the label says the loop's previous iteration moved it.
- Assigning a whole place clears the paths under it.
- Assigning to a part of a moved value is O0001.
- Writing through a reference reads the reference.
- `StorageLive` and `StorageDead` clear a local, so a `let` in a loop body is fresh each iteration.
- Each place and code is reported once per span.

**Ghost and spec code** are not in KIR, so they may read moved values. The prover treats every variable as a value, so this is sound.

## 9. As built: borrows (KEEL-072)

`check_borrows` (`borrows.cpp`) runs after `check_moves` in the ownership pass. It works in four steps over each KIR body.

1. **Loans.** Each `&`/`&mut`/slicing statement is a loan of its place. What carries each loan is found once, flow-insensitively, to a fixpoint:
   - the local the reference is stored in;
   - a local a second-class value is copied, cast or built into from a carrier;
   - a reborrow through a carrier (which carries the outer loans too);
   - the result of a call, from its first second-class argument (rule 5).
   Each second-class parameter carries a "parameter" origin, for O0006.
2. **Liveness.** Backward dataflow of locals. A whole assignment kills, a write into a part reads the local, and a return reads `_0`. A loan is live at a statement when a local carrying it is live just before it, so a loan ends at its last use.
3. **Conflicts.** Each access (read, move, write, `&`, `&mut`) of a place is checked against the live loans of overlapping places. Conflict paths keep derefs and treat an index as any element. A reference's own loans are on what it points into, a path rooted elsewhere, so using the reference never overlaps them.
   - A `&` loan permits reads and `&`; a `&mut` permits nothing.
   - Passing or copying `r: &mut T` is a `&mut` borrow of `*r` (BUG-0037), not a read of `r`.
   - A borrow that conflicts is O0002; another use under `&mut` is O0003; a move or write under `&` is O0004.
   - Each loan reports its first conflict only.
4. **Second-class rules.**
   - O0005: a struct field, an enum payload (each type's span, recorded in `hir::AdtField::span` and `AdtVariant::payload_spans`) or an array element type (a local's, once per type and function) that is second-class.
   - O0006: the origins `_0` carries, when the result is second-class. Only the first second-class parameter's origin, and loans through a deref of that parameter, are allowed. Reported once per function.

**Simplifications, all conservative:**
- Carrying is flow-insensitive: a variable that held a loan, then a different one, keeps both alive.
- There are no two-phase borrows: `f(&mut a, a.len)` is O0003 (keel-ownership(7) BORROWS says so).
- An index is the whole array.

**Tests.** The ownership corpus (`regress/own/`) has 75 traps and 49 must-pass functions; `regress/own/count.ktest` holds the W4 gate's 100.


## 10. As built: the aliasing validator (KEEL-075)

`check_aliasing` (`aliasing.cpp`) is a second check of what step 3 of section 9 checks (O0002 to O0004). It is written apart from `borrows.cpp`, sharing only the language's type rules (`is_copy`, `is_second_class`) and KIR itself.

It answers the same question in a different way:

| | Borrow checker | Validator |
|---|---|---|
| What a local holds | one set per local for the body, to a fixpoint | per program point, forwards: a whole assignment replaces it, jumps join |
| Is a local used again | backward liveness, solved once | a forward search from each access to a read, stopping at a whole assignment or `StorageDead` |
| Do two places overlap | encoded paths, compared as integers | projections compared step by step |

**Why it accepts all that the checker accepts:**
- The validator only counts a loan live when a local holds it at that point, and that local is read later before being replaced.
- Such a local is live in the checker's sense, and it carries that loan in the checker's flow-insensitive sets.
- So the validator's live loans at each point are a subset of the checker's. Both apply the same conflict rules to the same accesses.

The law (ALIAS-001) is therefore a test of the checker. Anything the validator reports in a program the checker accepted is a loan the checker forgot.

**Where it runs:**
- In assertion builds (`KEEL_ASSERTIONS`: the dev and sanitizer presets, so every test in debug CI), after the move and borrow checkers. It runs only when they reported nothing.
- A finding is an internal compiler error: "the aliasing validator disagrees with the borrow checker", then one line per access, with the loan and function. Exit 3.
- Release builds skip it.

**Why it is not the checker:**
- It is slower: one forward search per local per statement.
- Its findings are not diagnostics: it does not dedupe, and its messages name KIR accesses, not source.

Being more precise, it also shows where the checker is conservative. About 3% of the generated programs that the checker rejects, the validator accepts. That is the flow-insensitivity of section 9, and it is allowed in that direction.

**Tests:**
- `unit/own`: on its own, without the checker, the validator finds every O0002 to O0004 trap in `regress/own/` and reports nothing outside the trap functions. It accepts `borrows-ok.kl`.
- `unit/driver`: with the checker off (`make_own_pass(false)`), a trap becomes the internal error.
- `prop/own` ALIAS-001: generated programs, heavy on rebinding, reborrows, calls that lend and `if`s.
- Mutation: mutants that weaken the validator are caught by the unit tests. Mutants that make the checker unsound are caught by ALIAS-001 alone (KEEL-075 DEVLOG).

**Found so far:** BUG-0037, passing a `&mut` under a shared reborrow through it. Since the fix, section 9's step 3 counts an operand of type `&mut T` as a `&mut` borrow of what it points to.

## 11. As built: generic code (KEEL-027)

The ownership pass sees only instances (architecture 07 section 17), so a generic's body is checked once per type it is used at.
- A body that is right for a Copy type and wrong for another, like `let t = *a` with `T = Option<&mut u32>`, is reported at the body. Its diagnostic carries a note naming the instance (`note_instance`): "in the instance `take<Option<&mut u32>>`".
- The instances that are fine report nothing.
- A `T: Copy` bound moves the error to the call that breaks it, in the type checker.
- References are allowed as type arguments, which is why the check is per instance and not generic: the second-class rules depend on the concrete type.
- Trait impls' methods (KEEL-028) are ordinary functions to this pass. An operator on a type with `impl Eq` or `impl Ord` arrives as a call with two shared borrows, so `a == b` borrows and never moves.

## 12. As built: drop elaboration (KEEL-073)

The C backend compiles HIR, so drops are put into HIR: after erasure, before code generation (the erase pass), on the exec program alone. The ownership pass, which has accepted the program, is not repeated; an independent checker on KIR checks the result.

**What needs dropping** (`hir::needs_drop`): a struct or enum with an `impl Drop` (`Adt::drop`, the impl's `drop`, set by lowering), and anything containing one: a field, a payload, an array's element, a generic's argument. References own nothing. Such a type is not Copy: `types::copyable` and `own::is_copy` both say so, so `T: Copy` and `[x; n]` refuse it (T0001), and a copy can never be dropped twice.

**The elaborator** (`own::elaborate_drops`, `drops.cpp`) walks each function in evaluation order and keeps, for each owned local, whether its value is there: Init, Uninit, or Maybe (one path moved it). Once a field moves out, the local is split, one state per field. Moves are reads as values: a local or a field path read where a value is wanted (an argument, a `let`, a struct field, a block's value). Borrows (`&`, `&mut`), `*`, indexing, `.len`, a field's base and a matched subject only look.

- **Scopes.** Each block, match arm, statement (for its temporaries) and the parameters are a scope. Each way out of one drops, innermost scope first and each scope's locals in reverse order, what it still owns:
  - its end: the block's value is computed into a local first, then the drops, then the value;
  - `return`, `break`, `continue`: the scopes they leave;
  - a function's end: its locals, then its parameters.
- **Flags.** A path dropped while Maybe gets a flag: a `bool` local, true while the value is there. It is set false where the path moves (`{ f = false; x }`) and true where it is given a value. A struct without its own `drop` is flagged field by field, since a field may move on its own. Fields that are all there, or all gone, are one value again; fields that each may be are not merged. A first pass finds the flags, and each loop's state at its head by iterating to a fixpoint. A second pass rewrites with them. `Function::drop_flags` records what each flag stands for.
- **Assignment** `x = v` computes `v`, drops what `x` held (if it held anything), then writes. An element's index is computed once, first.
- **Temporaries.** A value that needs dropping, made and read as a place (`make().f`, `&make()`, `match make()`), becomes a `Temp`: stored in a local of its statement, dropped at the statement's end. In a condition (`if`, `while`, a guard), it is dropped before the branch runs. A loop with one becomes `while true { let b = c; drops; if !b { break }; ... }`. `make()` as a statement and `let _ = make()` are dropped at once.
- **Match.** An arm that binds by value a part that needs dropping takes the whole subject: each `_` over such a part becomes a hidden binding of the arm, dropped at its end, and the subject is Uninit there. Such an arm cannot have a guard: the arms after it test what it moved, which is O0001. A part of a type with its own `drop` cannot be moved out at all (O0007, `moves.cpp`).

**The drop checker** (`own::check_drops`, `dropcheck.cpp`) runs in assertion builds on KIR lowered from the elaborated HIR (KIR has a `Drop` statement; a flagged drop is a branch on its flag). Like the aliasing validator, it asks the elaborator's question differently:
- **Flag values.** It follows each combination of flag values as a world of its own, so in each world every part is plainly there or not. Flagged drops are checked exactly.
- **Control flow.** It reads only KIR's control flow, not HIR's scopes.

In each world, a value moved, dropped, borrowed or matched must be there, and one written over must not be. Nothing may still own a value at the end of its storage or at a return. A disagreement is an internal compiler error. Law DROP-001: on generated programs heavy with moves, flags, temporaries and arms, every program the ownership pass accepts passes the checker (`own/DROP-001`). The checker's own tests feed it programs that are wrong on purpose: never elaborated, or elaborated twice.

**Found by it** while it was being built:
- `&mut x` as an argument read as a move of `x`;
- two fields each Maybe merged into one flag that a field's move never cleared;
- a whole-struct flag left stale by a field's move.

## 13. As built: the refill rule (KEEL-091)

- **Moves (`moves.cpp`).** A move out of a place through a reference or an index (`Cut::through`), normally O0007, is allowed when `refilled()` finds a write to the same place in this KIR statement or the next. StorageLive/Dead and whole-local constant assignments, the index temporaries of the write, are skipped. The place is then *vacated* (`vacated_`, with the statement that moved it) until `assign()` writes it again. Any read that may overlap it in between is O0001 (`vacant_use`). Vacated places are per block, and a block's end clears them: a refill is always in the same block.
- **One place, two temporaries.** `a[1]` lowers its `1` to a new temporary each time, so `same()` compares index locals by the constant each last held in the block (`known`). `may_overlap()` treats two indexes as one element unless both are known and differ, which is conservative for reads.
- **Drops (`drops.cpp`).** A consumed `*r`, `a[i]`, or field with no local path (`p.a` with `p: &mut T`, `a[i].f`) records its `place_key` (a literal index by value, `[#1]`). The write that puts the value back finds the key, computed before a non-local index is hoisted, and drops nothing: the old value moved out. The drop checker (`dropcheck.cpp`) checks this independently. It caught the literal-index case before it shipped, but not the field case (BUG-0068, a double drop until KEEL-111): `moves-refill-ok.kl` held it, as a `keel check` test the checker never ran on. The driver test `erase: the must-pass ownership cases…` now runs those files through elaboration and the checker.
- **Why it is sound:** nothing runs between the move and the write but the write's own operands, and Keel has no unwinding. No code can observe the empty place except through a read in those operands, which is O0001. std.mem's `swap` and `replace` are written in Keel this way.

## 14. As built: trusted code (KEEL-080)

- **Trusted code is checked as all code is.** Moves, borrows, drops, the aliasing validator and the drop checker run on it unchanged: only proofs are skipped (keel-trusted(7)).
- **A raw pointer is a plain value.** It is Copy (`is_copy`), not second-class, and may be stored. It borrows nothing: `&x as *T` borrows `x` only for the cast.
- **A dereference through it** is a `Deref` projection like a reference's. The KIR validator accepts it, and moves through it are refused as through any reference (O0007), so `*p` reads need a Copy `T`.
- **`slice_from_raw`** returns a reference whose call borrows from no argument, since a pointer is not a reference.
