---
title: keel-agents(7)
section: manual
man: "7"
summary: A compact guide for AI agents writing Keel code and proofs. Printed by keel guide.
---

# keel-agents(7)

## NAME

keel-agents: how an AI agent should work on a Keel codebase

**Available:** W6 (KEEL-105: `keel guide` prints this page)

## SYNOPSIS

```sh
keel guide
```

## DESCRIPTION

This page is for an agent, such as an AI coding assistant, that writes or changes Keel code. `keel guide` prints it, as Markdown, so an agent can read it without the manual. Every package made by `keel new` has an `AGENTS.md` that says to read it, and repeats the rules.

Keel proves every function meets its contract when it compiles. So the work is a loop: change the code, ask keel what it could not prove, and fix that.

## THE LOOP

```text
1. Read the laws, contracts and tests that apply: they are the requirements.
2. Edit the code. Keep each function small.
3. keel check --diag=json        fast: syntax, names, types, ownership
4. keel prove --diag=json --fail-fast
5. exit 0        -> keel test, keel fmt, then commit
   a V code      -> read its counterexample and help; fix the code, or give the prover a fact
   V0011         -> the solver gave up: split the function, add assert steps, or a lemma
6. Repeat from 2.
```

Exit statuses: `0` success, `1` errors in the source, `2` a bad command line or keel.toml, `3` a compiler bug (report it; do not work around it).

## RULES

- **Never weaken or delete a `law`, `ensures`, `invariant` or test to make a proof pass,** unless a human asked for that change. They are the human's requirements.
- **Never add `trusted`, `assume` or `extern`** without a human-approved reason recorded in the change. `keel audit` lists all of them; it should list nothing new after your change.
- **Prefer facts to rewrites.** Add a loop invariant, an `assert` step or a lemma before restructuring working code.
- **Keep functions small.** One failing obligation in a small function is easy to find and fix.
- **Run `keel fmt` before committing,** so diffs stay small.

## COMMANDS

| Command | Use |
|---|---|
| `keel check --diag=json` | Everything but proving, fast. Run it after every edit |
| `keel prove --diag=json --fail-fast` | Prove, stopping at the first failure |
| `keel prove --explain f` | Every obligation of `f`: its goal, its status and what was known there |
| `keel explain V0006 --diag=json` | A code's manual entry: what it means, how to fix it, an example |
| `keel test` | Prove, then run the `test` blocks |
| `keel run` | Prove, build and run `main` |
| `keel fmt` | Lay the code out canonically; `keel fmt --check` lists the files it would change, and exits 1 if there are any |
| `keel new name` | A new package: keel.toml, `src/main.kl` (`--lib`: `src/lib.kl`) and AGENTS.md |
| `keel audit --json` | Everything trusted rather than proven |
| `keel check --diag=sarif` | One SARIF log, for code-scanning tools |

Without a file, each works on the package of the nearest keel.toml. Proofs are cached in the package's `.keel/cache/proofs`, so an unchanged obligation is not proven again: `--explain` marks it `(cached)`. With `--diag=json` a success prints only the header and the summary; plain `keel prove` says how many obligations it proved.

**Reading `--explain`:** goals are written over the prover's variables: `x@2` is `x` after its second assignment, `%t@1` a value with no source name (a `for` range's ends, a temporary). "knowing" is what the path assumes there: if the fact you need is missing, state it (keel-prove(1) EXPLAIN).

## READING THE JSON

`--diag=json` prints one JSON object per line: a header, one line per diagnostic, a summary (keel-diagnostics(5)). Read these fields of a diagnostic:

| Field | Meaning |
|---|---|
| `code` | What went wrong: `V0003`. `keel explain` says more |
| `file`, `line`, `col` | Where, from 1; columns count characters |
| `message` | One line |
| `labels` | Other places involved, each with its `text`: the ensures that failed, the loop |
| `counterexample` | A variable-to-value map: a state the prover believes possible |
| `help` | One concrete next step |

The last line, `{"summary":{"errors":N,...}}`, says whether you are done.

## FIXING A V CODE

First ask of the counterexample: **can this state really happen?** If yes, the code (or a caller) is wrong: fix it. If no, the prover is missing a fact: state it.

| Code | Usual fix |
|---|---|
| V0001 precondition | The caller must establish the callee's `requires`: check, or add a `requires` to the caller |
| V0002 postcondition | Fix the code, or the `ensures`; a callee's weak `ensures` is a common cause |
| V0003 overflow | Add a `requires` bounding the operands, widen the type, or use `+%` if wrapping is meant |
| V0004 index | Check the index, or state its bound in a `requires` or loop invariant |
| V0005, V0006 loop invariant | Inside a loop only the invariants are known about what it changes: state every bound and relation the body needs |
| V0007 termination | Give the `while` a `decreases` that shrinks every iteration; prefer `for` |
| V0008 assertion | As V0002, for an `assert` |
| V0009 division | Show the divisor is not zero |
| V0010 cast | Show the value fits the target type, or use a wider one |
| V0011 unknown | Split the function, add `assert` steps, prove a lemma; avoid multiplying two variables |
| V0012 invariant | Re-establish the struct's invariant before every return and when building a value |
| V0013 law | Prove it with a `by` block, or a lemma |

Tips that fix most proofs:

- **Loops:** the prover knows only the invariants about variables a loop changes. Say everything: bounds (`i <= a.len`), what has been done (`forall j in 0..i: ...`) and what has not changed.
- **Quantifiers** are used for the instances the proof mentions. When a `forall` fact seems ignored, mention the instance: `assert a[k] <= key`.
- **Order facts pairwise.** Write sorted as `forall i in 0..a.len: forall j in i..a.len: a[i] <= a[j]`, not over adjacent pairs.
- **A callee's body is invisible.** Only its `ensures` is known at the call, so make it say what callers need.

keel-proving(7) has the full checklist.

## SYNTAX CHEAT SHEET

A whole program that proves, which this page's tests check:

<!-- test: check W4 -->
```keel
use std.io

/// A bounded counter: the invariant holds for every value of the type.
pub struct Counter {
    pub n: u32
} invariant n <= 100

pub enum Shape { Dot, Square(u32) }

/// Fields one per line, no commas; an array field, filled by a repeat literal.
pub struct Buf {
    data: [u8; 4]
    len: usize
} invariant len <= 4

pub fn new_buf() -> Buf = Buf { data: [0; 4], len: 0 }

/// Several `ensures`: every one must hold.
pub fn sign(x: i32) -> i32
    ensures -1 <= result && result <= 1
    ensures (x > 0) == (result == 1)
= if x > 0 { 1 } else if x < 0 { -1 } else { 0 }

/// Pairwise order (keel-proving(7) QUANTIFIERS).
spec fn sorted(a: &[u32]) -> bool = forall i in 0..a.len: forall j in i..a.len: a[i] <= a[j]

pub fn area(s: Shape) -> u64
    ensures match s {
        Dot => result == 0
        Square(w) => result == (w as u64) * (w as u64)
    }
= match s {
    Dot => 0
    Square(w) => (w as u64) * (w as u64)
}

impl Counter {
    /// One more, saturating at 100.
    pub fn bump(&mut self)
        ensures self.n == (if old(self.n) < 100 { old(self.n) + 1 } else { 100 })
    {
        if self.n < 100 { self.n += 1 }
    }
}

/// The index of the first zero, if any.
pub fn first_zero(a: &[u32]) -> Option<usize>
    ensures match result {
        Some(i) => i < a.len && a[i] == 0
        None => forall i in 0..a.len: a[i] != 0
    }
{
    var i: usize = 0
    while i < a.len
        invariant i <= a.len
        invariant forall j in 0..i: a[j] != 0
        decreases a.len - i
    {
        if a[i] == 0 { return Some(i) }
        i += 1
    }
    None
}

/// The sum of the bytes, bounded by the length.
pub fn total(a: &[u8]) -> u64
    requires a.len <= 1000
    ensures result <= 255 * (a.len as u64)
{
    var s: u64 = 0
    for i in 0..a.len
        invariant s <= 255 * (i as u64)
    {
        s += a[i] as u64
    }
    s
}

/// A fact proven once, used wherever it is called.
lemma small_sum(a: u64, b: u64)
    requires a <= 10 && b <= 10
    ensures a + b <= 20
{}

law counter_bounded(c: Counter): c.n <= 100

fn main() {
    var c = Counter { n: 99 }
    c.bump()
    c.bump()
    assert(c.n == 100)
    let xs: [u32; 3] = [4, 0, 7]
    match first_zero(&xs) {
        Some(i) => io.println_u64(i as u64)
        None => io.println("none")
    }
    let w: u8 = 250
    assert(w +% 10 == 4)
    assert(sign(-5) == -1)
    assert(new_buf().len == 0)
    io.println_u64(area(Shape.Square(3)))
}

test "a dot has no area" {
    expect(area(Shape.Dot) == 0)
}
```

Statements end at the end of a line, unless the line ends with an operator or an open bracket (keel-lexical(7)). `let` binds once, `var` may be assigned. `a.len` is a slice's or array's length; `[T; N]` is an array type and `[v; N]` an array of `N` copies of `v`. `+%`, `-%` and `*%` wrap, in contracts too; `+` must not overflow. `x as T` must fit `T`. `Some` and `None` need no prefix, and a variant of your own enum is `Shape.Square` unless the expected type says which enum it is.

## CONTRACTS, PRECISELY

- **Several clauses** of one kind (`requires`, `ensures`, `invariant`) all hold: they are joined with `&&`.
- **`old(e)`** is the whole of `e` at entry: in `old(self.data[self.len - 1])`, `self.len` is the entry's too.
- **`result`** is the return value, in `ensures` only.
- **Precedence:** `==>` binds more loosely than `||` and `&&`, and `<==>` more loosely still. A `forall` or `exists` body runs as far right as it can, so write `P ==> (forall j in 0..n: Q)` with the parentheses (keel fmt adds them). Arithmetic in contracts is mathematical: `a + b` does not overflow there. keel-syntax(7) has the table.
- **A `while` invariant** holds before the first iteration and after each one. **In a `for` invariant,** `i` is the index of the iteration about to run, so after `for i in 0..n` the prover knows `i == n`. A `for` gets its bounds and termination for free.
- **`expect(c)`** in a `test` block is checked when the test runs, not proven; after it, the proof assumes `c`.
- **A callee is known only by its contract.** Make each `ensures` say everything its callers need: for a container, say what is unchanged too (`forall j in 0..old(self.len): self.data[j] == old(self.data[j])`).

## SEE ALSO

[keel-proving(7)](keel-proving.7.md), [keel-errors(7)](keel-errors.7.md), [keel-diagnostics(5)](keel-diagnostics.5.md), [keel-contracts(7)](keel-contracts.7.md), [keel-new(1)](keel-new.1.md)
