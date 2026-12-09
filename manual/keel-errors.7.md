---
title: keel-errors(7)
section: manual
man: "7"
summary: Every diagnostic code with what it means and how to fix it.
---

# keel-errors(7)

## NAME

keel-errors: diagnostic reference

## DESCRIPTION

Codes are stable forever. `keel explain CODE` prints the matching entry. Machine-readable output is described in [keel-diagnostics(5)](keel-diagnostics.5.md).

## LEXER

### L0001: unexpected character

**Meaning:** A character that cannot start a token (`$`, `#`, `é` outside a string), invalid UTF-8, a control character such as a lone CR, or a malformed integer literal (`017`, `0X1F`, `0b102`, `1__0`, `5u7`).

**Fix:** Remove or replace it. Identifiers are ASCII only. The message names the exact rule from keel-lexical(7).

### L0002: unterminated string

**Meaning:** A string or byte literal reached the end of its line.

**Fix:** Close the quote. Strings cannot span lines; use `\n`.

### L0003: invalid escape

**Meaning:** An unknown escape after `\`, `\xHH` above `\x7F` in a string, or `\u{…}` that is not a Unicode scalar value (or is used in a byte literal).

**Fix:** Use one of `\n \r \t \\ \" \' \0 \xHH \u{...}`. For non-ASCII text in a string, use `\u{…}`.

### L0004: literal does not fit its type

**Meaning:** A suffixed integer too big for its type (`300u8`), or a byte literal that is not exactly one byte (`b''`, `b'ab'`, `b'é'`).

**Fix:** Use a wider type or a smaller value.

## PARSER

**One mistake, one message.** After a syntax error the parser skips to the end of the statement, or to the next line that starts with an item keyword (keel-lexical(7) NEWLINES), and does not report further errors in the same statement: they are almost always consequences of the first. A misspelled keyword (`require`, `lte`, `fun`) gets a "did you mean" hint.

### P0001: expected expression

**Meaning:** An expression was required here: after an operator, after `=`, in a contract, or as an argument. The message names what was found instead, including "end of line".

**Fix:** Check for a missing operand or a stray operator. Remember that an operator at the *start* of a line begins a new statement (keel-lexical(7) NEWLINES).

### P0002: expected token

**Meaning:** A specific token was required. The message lists every token that would have been accepted and names what was found: `expected `,` or `)`, found `b``.

**Fix:** Insert it. Two statements on one line need a `;` between them.

### P0003: struct literal in condition

**Meaning:** `if Point { .. } == p {` is ambiguous.

**Fix:** Wrap the literal in parentheses.

### P0004: contract in wrong position

**Meaning:** `requires`, `ensures` or `decreases` after the body or inside a block, or `invariant` on a function.

**Fix:** Move the clause between the signature and the body.

### P0005: non-associative operators chained

**Meaning:** `a ==> b <==> c` or `a .. b .. c`.

**Fix:** Add parentheses.

### P0006: nested too deeply

**Meaning:** Expressions or blocks are nested more than 256 levels deep. The limit keeps the compiler from running out of stack on generated or hostile input; no hand-written program comes close.

**Fix:** Split the expression with `let` bindings, or move inner blocks into functions.

## NAMES

### N0001: unknown name

**Meaning:** No item, local, import, prelude or built-in name is called this here (lookup order: keel-modules(7)).

**Fix:** Check spelling, or add a `use`. The closest visible name is suggested when one stands out:

```text
error[N0001]: unknown name `lenght`
help: did you mean `length`?
```

### N0002: duplicate definition

**Meaning:** Two items with the same name in one module, or two parameters, fields, variants or pattern bindings with the same name in one place. Items, types and values share one namespace.

**Fix:** Rename one. The note points at the first definition.

### N0003: private item

**Meaning:** The item exists in another module but is not `pub` there: a function, type, constant, law, field or method named from outside its module (keel-modules(7)).

**Fix:** Mark it `pub` in its module, or use a public API.

### N0004: import cycle

**Meaning:** Modules import each other in a cycle (`a -> b -> a`). It is reported once, at the `use` that closes the cycle.

**Fix:** Move what both modules need into a third module that both import.

### N0005: `old` outside postcondition

**Meaning:** `old(e)` only means something in `ensures` and loop invariants: the value of `e` when the function was entered.

**Fix:** Remove `old`, or move the expression into a contract.

### N0006: `result` outside `ensures`

**Meaning:** `result` names the return value only in `ensures`.

**Fix:** Use a local variable.

### N0007: `self` outside a method

**Meaning:** `self` names the value a method was called on, the struct in its `invariant`, or the value in a type alias's `where`. Anywhere else there is no such value.

**Fix:** Add a `self`, `&self` or `&mut self` parameter, or name the value you mean.

## TYPES

### T0001: type mismatch

**Meaning:** Expected one type, found another. The message names both (`expected u32, found bool`), and a literal too big for its type is reported the same way. The typing rules are in keel-types(7) TYPE CHECKING.

**Fix:** Convert explicitly with `as` (proven) or fix the value.

### T0002: wrong number of arguments

**Meaning:** A call passes more or fewer arguments than the function has parameters (`expected 2 arguments, found 1`).

**Fix:** Fix the call.

### T0003: not callable

**Meaning:** Calling something that is not a function.

**Fix:** Check the name.

### T0004: unknown field

**Meaning:** No such field or method on this type (with a did-you-mean when one is close), a struct literal that gives a field twice or leaves one out, or a struct pattern naming a field the struct does not have.

**Fix:** Check the spelling, and give every field once. Fields may be private.

### T0005: non-exhaustive match

**Meaning:** Some value of the subject's type is matched by no arm without a guard. The message names one, such as `Rect(_, _)` or `Some(5..=255)`. Guarded arms do not count (keel-control(7) MATCH).

**Fix:** Add an arm for it, or a `_` arm.

### T0006: assignment to immutable binding

**Meaning:** Assigning to a `let` or to a parameter, or to a field or element of one, or through a `&` reference. All are immutable. Calling a `&mut self` method on one is the same mistake.

**Fix:** Declare it with `var`, copy a parameter into a `var` first, or take a `&mut` reference.

### T0010: spec or ghost value in executable code

**Meaning:** A `spec fn`, `lemma`, law, ghost variable, or a spec-only construct (`forall`, `exists`, `==>`, `<==>`) used where compiled code needs a value (keel-contracts(7) MODES).

**Fix:** Compute the value in exec code; use specs only in contracts.

### T0011: trusted-only construct outside trusted code

**Meaning:** a raw pointer operation (`*p`, `p.add(n)`, a cast to or from a pointer), `slice_from_raw`, or `assume`, in verified code (keel-trusted(7)). Holding, passing and comparing pointers is allowed anywhere.

**Fix:** Wrap the access in a small `trusted fn` with a contract, or a `trusted { ... }` block that says what it learned with `assume`.

### T0012: spec-only type in executable code

**Meaning:** `int`, `nat`, `seq`, `set` or `map` as the type of something compiled: an exec function's parameter or return type, a struct field, a `let` or `var`, or a cast.

**Fix:** Use machine types in code; spec types in contracts.

### T0013: static assertion failed

**Meaning:** A `const _ = assert(cond)` whose condition is false when the program is compiled (keel-layout(7) STATIC CHECKS). For a comparison, the message gives both sides' values: `size_of::<GdtEntry>()` is 9, not 8.

**Fix:** Fix the type's layout, or the assertion.

### T0020: trait law not proven

**Meaning:** An `impl` does not satisfy a law of its trait: for some values of the type, the law's rule is false with the impl's methods. Reported by `keel prove`, at the impl, with the law's name and a counterexample. Every law of a trait is proven for every impl of it (keel-generics(7) TRAITS).

<!-- test: fail:T0020 W4 -->
```keel
trait Sized {
    fn size(&self) -> u8
    law small(a: Self): a.size() < 10
}

struct Big {
    n: u8
}

impl Sized for Big {
    fn size(&self) -> u8 = self.n // n may be 10 or more
}
```

**Fix:** Fix the impl's methods so the law holds, or, if the law is what is wrong, the trait. A method whose body is a block is opaque to the law: give it an `=` body, or an `ensures` in the trait that the law can use.

## OWNERSHIP

### O0001: use of moved value

**Meaning:** The value, or a part of it, was moved earlier (the note shows where), on some path to this use. Its type is not `Copy` (keel-types(7) COPY AND MOVE).

**Fix:** Borrow with `&` or `&mut` instead of moving, move a copy of the part you need, or assign the variable a new value before using it again.

### O0002: conflicting borrow

**Meaning:** A borrow of a place while a loan of an overlapping place lasts and forbids it: a `&mut` while any `&` or `&mut` of it is in use, or a `&` while a `&mut` of it is in use (keel-ownership(7) BORROWS). The note shows the other loan.

**Fix:** Finish using the other reference first: a loan ends at its last use. Or borrow a part that does not overlap (another field).

### O0003: use while mutably borrowed

**Meaning:** A read, write or move of a place, other than through the reference, while a `&mut` loan of an overlapping place is still in use. The note shows the loan.

**Fix:** Use the reference instead, or move this use after the reference's last use.

### O0004: move while borrowed

**Meaning:** Moving a value out of a place, or assigning to it, while a `&` loan of an overlapping place is still in use: the reference would see the value change or go. The note shows the loan.

**Fix:** Finish using the reference first, or copy what it needs.

### O0005: reference stored in data structure

**Meaning:** A second-class type (one containing a reference: `&T`, `&mut T`, `&[T]`, `str`, `Option<&T>`, ...) is the type of a field of a struct, a payload of an enum, or an element of an array. Those are stored; second-class values may only be parameters, locals, temporaries and results (keel-ownership(7) BORROWS).

**Fix:** Store an index or an owned value instead. See keel-ownership(7) §PATTERNS.

### O0006: returned reference has the wrong source

**Meaning:** A function's second-class result must borrow only from its first reference parameter (`self` in methods): the parameter itself, a reference through it, or a call's result whose first reference argument is it. This one borrows from another parameter, from a local, or from a parameter of a function that has no reference parameter.

**Fix:** Reorder parameters so the source comes first, or return an index or an owned value.

### O0007: cannot move out of this place

**Meaning:** A value that is not `Copy` would be moved out through a reference (`*p`, or a field of what `p` points at) or out of an array or slice element, which would leave that place without a value. Or a part would be moved out of a value whose type has its own `impl Drop` (a field, or a payload bound by value), which its `drop` needs whole (keel-ownership(7) DROP).

**Fix:** Borrow it (`&*p`, `&a[i]`, `&r.buf`), or move the whole owner.

## VERIFICATION

### V0001: precondition may not hold

**Meaning:** At this call, the callee's `requires` is not proven.

**Fix:** Establish it before the call, or add it to your own `requires`.

### V0002: postcondition may not hold

**Meaning:** On some path the `ensures` is not established.

**Fix:** Check the counterexample's path. Fix code or weaken/strengthen the contract.

### V0003: arithmetic overflow possible

**Meaning:** A machine operation may exceed its type's range.

**Fix:** Add a precondition or invariant bounding the values, use a wider type, or use `+%` if wrapping is intended.

### V0004: index out of bounds possible

**Meaning:** `a[i]` with `i < a.len` not proven, or a slicing `a[lo..hi]` with `lo <= hi <= a.len` not proven.

**Fix:** Add the bound to a `requires` or loop invariant. In a loop over `0..a.len` the bound comes free.

### V0005: loop invariant may not hold on entry

**Meaning:** The invariant is false before the first iteration.

**Fix:** Fix initialization or the invariant.

### V0006: loop invariant may not be preserved

**Meaning:** One iteration can break the invariant.

**Fix:** Strengthen the invariant with the facts the body relies on.

### V0007: termination not proven

**Meaning:** `decreases` does not strictly decrease, or may go negative.

**Fix:** Fix the measure, or add one: a `while` and a recursive function need `decreases` (keel-functions(7) TERMINATION). If the function truly may run forever, it returns `never` (or, from W5, is marked `@may_diverge`).

### V0008: assertion may not hold

**Meaning:** An `assert` is not proven.

**Fix:** Add facts before it. `assert` is not a run-time check, except under `--paranoid` (keel-build(1) PARANOID).

### V0009: division by zero possible

**Meaning:** Divisor not proven non-zero (or `MIN / -1`).

**Fix:** Add `requires d != 0` or a check.

### V0010: cast may lose information

**Meaning:** Narrowing `as` not proven to fit.

**Fix:** Prove the range, or use `num.trunc`.

### V0011: solver gave up (unknown or timeout)

**Meaning:** The prover could neither prove nor refute the obligation in time. The message is `not proved: ...` when the obligation needs a construct the prover does not handle yet (a loop, an index, a quantifier, a struct); it names the construct and the wave that proves it (keel-proving(7)).

**Fix:** See keel-proving(7) checklist. Split the function, add asserts or lemmas, or raise `@timeout`. **Never ignored.**

### V0012: type or struct invariant may not hold

**Meaning:** A struct value is built, passed, returned or changed (a field assigned) where its `invariant` may not hold, or a value flows into a refinement type (`Port`) where its `where` may not hold. A `&mut self` method may break its struct's invariant, but must restore it before each return. Where each is proven: keel-contracts(7) VERIFICATION.

**Fix:** Establish the invariant before the value escapes: check the values first, or state what the caller must give (`requires`).

### V0013: law may not hold

**Meaning:** A `law` claim is not proven.

**Fix:** Check the counterexample: the rule or the code is wrong. Add a `by` block with hints if neither is.

### V0014: `unreachable()` may be reached

**Meaning:** A path to `unreachable()` exists.

**Fix:** Use `panic`, or prove the path impossible.

### V0015: shift amount may be too large

**Meaning:** `a << n` with `n < bits` not proven.

**Fix:** Bound `n`.

### V0016: string slice may split a character

**Meaning:** `s[i..j]` on a `str`, where `i` or `j` may not be a character boundary: it may fall inside a character's UTF-8 bytes, and the slice would not be valid UTF-8 (std.str(3) WHAT THE PROVER KNOWS).

**Fix:** Slice where `str.find` or `str.find_str` found an ASCII byte or a whole string, step by `str.char_len`, or prove `str.is_boundary(s, i)`. To work with the bytes alone, slice `str.bytes(s)` instead: a `&[u8]` has no boundaries.

```keel
fn key(line: str) -> str {
    match str.find(line, b'=') {
        Some(i) => line[0..i]       // proven: `=` is ASCII, so i is a boundary
        None => line
    }
}
```

## CODEGEN AND DRIVER

### C0001: C compiler failed on generated code

**Meaning:** This is always a Keel bug.

**Fix:** Please report it with `keel build --diag=json` output.

### C0002: no `fn main()` to build

**Meaning:** keel-build(1) and keel-run(1) build a program, and a program starts at `fn main()`, which takes no parameters and returns `()`. This file has none.

**Fix:** Add one, or use `keel prove` (nothing to run) or `keel build --emit c` (C without a program).

### C0003: not available in a freestanding program

**Meaning:** keel-build(1) TARGETS: a freestanding build uses something that needs an operating system. That is a `fn main()` (a freestanding program exports its entry point instead), `std.io`, or the heap (`std.vec`, `std.box`). The diagnostic names what and where.

**Fix:** Export the entry point with `@export("kmain")`. Write output through your own device code (a UART, std.mmio(3)) and keep data in arrays, or build for `native`.

### D0001: invalid keel.toml

**Meaning:** The package's `keel.toml` is not the TOML subset keel reads, lacks a required key (`package.name`, `package.version`), has a value of the wrong type or outside its range, or asks for something not available yet (a freestanding target, cvc5, a dependency other than `std`). The message says which, at its place in the file.

**Fix:** See keel.toml(5) SYNTAX and KEYS.

### D0002: unknown key in keel.toml

**Meaning:** A table or key keel.toml(5) does not define. Unknown keys are errors so that a typo cannot silently change a build.

**Fix:** Check the spelling against keel.toml(5) KEYS; the help names the closest key when one is close.

### D0003: no keel.toml found

**Meaning:** A command was given no `.kl` file, and there is no `keel.toml` in the current directory or any parent (or in the directory it was given).

**Fix:** Give a `.kl` file, run the command inside a package, or create one with `keel new`.

## FORMATTER

### F0001: comment keel fmt cannot keep in place

**Meaning:** A `//` comment is somewhere keel-fmt(1) has no place for: inside an expression, an argument or parameter list, a type, or a signature. keel fmt only keeps comments above, or at the end of, an item, statement, field, variant, arm, contract or `impl` member (keel-fmt(1) rule 16). It never moves a comment elsewhere, so it leaves the file as it is.

**Fix:** Move the comment above the statement or item it is about, or to the end of its last line.

## WARNINGS

### W0001: unused variable

**Meaning:** Declared but never used.

**Fix:** Remove it or prefix with `_`.

### W0002: unused import

**Meaning:** `use` with no uses.

**Fix:** Remove it.

### W0003: parameter shadowed

**Meaning:** A local hides a parameter. This makes `old(x)` confusing.

**Fix:** Rename the local.

### W0004: unreachable match arm

**Meaning:** Every value this arm's pattern matches is matched by an earlier arm without a guard, so it never runs.

**Fix:** Remove it, or move it above the arm that covers it.

### W0100: flaky proof

**Meaning:** Under `keel prove --stability n`, the obligation's verdict was not the same under every solver seed: proven under some, unknown, timed out or refuted under others. The proof holds by luck, and an unrelated change can break it. Its note lists the seeds.

**Fix:** Treat it as V0011: split the function, add `assert` steps, prove a lemma, or avoid multiplying two variables, until it proves under every seed (keel-proving(7) STYLE THAT PROVES WELL).

## SEE ALSO

[keel-explain(1)](keel-explain.1.md), [keel-proving(7)](keel-proving.7.md)
