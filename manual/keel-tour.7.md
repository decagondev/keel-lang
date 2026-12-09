---
title: keel-tour(7)
section: manual
man: "7"
summary: A 20-minute tutorial covering programs, contracts, proofs, loops, data, laws and ownership.
---

# keel-tour(7)

## NAME

keel-tour: learn Keel in twenty minutes

## 1. Hello

```sh
keel new hello && cd hello
keel run
```

<!-- test: run W1 -->
```keel
use std.io

fn main() {
    io.println("hello, keel")
}
```

Statements end at newlines. Blocks use braces. `use` imports a module, and you refer to its items with a prefix (`io.println`).

## 2. Values and functions

```keel
let x = 5            // immutable
var n: u64 = 0       // mutable
n += x as u64        // no implicit conversions; `as` is checked by proof

fn square(x: i32) -> i64 = x as i64 * x as i64      // expression body
```

## 3. Your first proof

<!-- test: fail:V0003 W1 -->
```keel
fn add(a: u32, b: u32) -> u32 {
    a + b
}
```

```text
$ keel prove
error[V0003]: arithmetic overflow possible
 --> src/main.kl:2:5
  |
2 |     a + b
  |     ^^^^^ u32 addition may exceed u32.MAX
  = counterexample: a = 4294967295, b = 1
  = help: add a precondition, e.g. `requires a + b <= u32.MAX`, or use `+%` to wrap
```

Keel will not compile code that might overflow. State what callers must guarantee:

<!-- test: check W1 -->
```keel
fn add(a: u32, b: u32) -> u32
    requires a + b <= u32.MAX // math: this sum never overflows
    ensures result == a + b
= a + b
```

Now every caller must prove its arguments fit. Inside contracts, arithmetic is **mathematical**, so `a + b <= u32.MAX` means exactly what it says. See [keel-arith(7)](keel-arith.7.md).

## 4. Loops

<!-- test: check W2 -->
```keel
fn max_of(a: &[i32]) -> i32
    requires a.len > 0
    ensures forall i in 0..a.len: result >= a[i]
{
    var best = a[0]
    for i in 1..a.len
        invariant forall j in 0..i: best >= a[j]
    {
        if a[i] > best { best = a[i] }
    }
    best
}
```

An **invariant** is what stays true each time round the loop. `for` loops know their own bounds and termination, so you only state what is special about your loop. Every `a[i]` is proven in bounds, and nothing is checked at run time.

## 5. Data

<!-- test: check W3 -->
```keel
pub struct Ring {
    buf: [u32; 64]
    head: usize
    len: usize
} invariant head < 64 && len <= 64

impl Ring {
    pub fn push(&mut self, x: u32) -> bool
        ensures result == (old(self.len) < 64)
    {
        if self.len == 64 { return false }
        self.buf[(self.head + self.len) % 64] = x
        self.len += 1
        true
    }
}
```

A struct **invariant** holds whenever anyone can observe the struct. `old(e)` is the value of `e` when the function was entered.

## 6. Laws

<!-- test: check W3 -->
```keel
pub enum State { Open, Closed, Locked }

pub enum Event { Push, Pull, Lock, Unlock }

pub fn step(s: State, e: Event) -> State = match s {
    Open => if e == Push { Closed } else { Open }
    Closed => match e {
        Pull => Open
        Lock => Locked
        _ => Closed
    }
    Locked => if e == Unlock { Closed } else { Locked }
}

law no_lock_while_open(e: Event): step(Open, e) != Locked
```

A **law** is a rule about your program that must hold for all inputs. The compiler proves it. If someone later edits `step` and breaks the rule, the build fails with `V0013` and shows the event that breaks it.

## 7. Ownership

```keel
fn consume(v: Vec<u8>) { }

let v: Vec<u8> = Vec.new()
consume(v)
consume(v)          // error[O0001]: use of moved value `v`
```

`&T` lends read-only access, and `&mut T` lends exclusive access. References cannot be stored inside structs, so there are no lifetime annotations, ever. See [keel-ownership(7)](keel-ownership.7.md).

## 8. Touching hardware

```keel
trusted fn outb(port: u16, v: u8) {
    asm("outb %al, %dx", in("al") v, in("dx") port)
}
```

`trusted` code is not proven. Its contract is believed. Keep it tiny: `keel audit` lists all of it so reviewers know what to read. See [keel-trusted(7)](keel-trusted.7.md).

## 9. Where next

- When a proof fails: [keel-proving(7)](keel-proving.7.md)
- All the contract forms: [keel-contracts(7)](keel-contracts.7.md)
- Example programs: [keel-examples(7)](keel-examples.7.md)

## SEE ALSO

[keel-intro(7)](keel-intro.7.md), [keel(1)](keel.1.md)
