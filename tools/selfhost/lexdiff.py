#!/usr/bin/env python3
"""The self-hosted front end against the C++ one (KEEL-111, KEEL-112; docs/architecture/
13-bootstrap.md sections 7 and 8).

`keelc lex` and tests/tools/keel_lexdump print the same dump for the same file: every token with
its flags and position, every comment, every diagnostic with its labels, notes and help, and every
decoded literal. `keelc parse` and tests/tools/keel_frontdump (--stage parse) print the same tree,
as `keel check --dump-ast` prints it, and the same diagnostics. `keelc resolve` and
tests/tools/keel_namedump (--stage resolve, KEEL-113) print the same resolution of the program each
file is the root of, its std modules read from --std: every definition by number, every name use
and the resolver's diagnostics. `keelc check`, `keelc hir` and `keelc kir` are compared with
typedump, `keel check --dump-hir` and `keel check --dump-kir` the same way, and `keelc own` with
tests/tools/keel_owndump (KEEL-137): the KIR's spans. This compares them.

  lexdiff.py --ref LEXDUMP --new KEELC diff [--mutations N] [--seed S]
      Every .kl in the repository and every file of the lex and parse fuzz corpora, then N inputs
      made from them by seeded random edits (bytes flipped, spliced, cut short, invalid UTF-8,
      literals past every limit). Any difference in output or exit status fails; the first few
      inputs that differ are kept and named.

  lexdiff.py --ref LEXDUMP --new KEELC bench [--max-ratio R] [--rounds K] [--repeat N]
      Both lexers over the same corpus with --quiet, in one process each over the corpus
      repeated, best of K rounds, as one JSON line;
      fails when keelc-lex takes more than R times as long as the C++ lexer. With --record FILE
      (bench/selfhost.json), a run within the gate is appended to that history, which the site's
      benchmarks page charts.

  lexdiff.py validate FILE
      Checks the history: a list of runs, each with its date, keel, cc, both times and the ratio
      between them (the ctest bench/selfhost-history).
"""
import argparse
import concurrent.futures
import datetime
import json
import os
import platform
import random
import re
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SKIP = {"build", "site", ".keel", ".git", "node_modules", ".claude"}  # .claude: other worktrees
CORPORA = ["tests/fuzz/lex/corpus", "tests/fuzz/parse/corpus"]

# Pieces the random edits insert: the starts of every literal and comment, escapes, suffixes,
# limits just past every integer type, and bytes that are not UTF-8 or are surprising in it.
PIECES = [b'"', b"'", b"\\", b"\\u{", b"}", b"0x", b"0b", b"0o", b"_", b"u8", b"i64", b"usize",
          b"1e", b".", b"//", b"/*", b"\n", b"\r", b"\t", b"\xc3", b"\xa9", b"\xf0\x9f",
          b"\xed\xa0\x80", b"\xff", b"\x00", b"\xe2\x80\xae", b"18446744073709551616",
          b"340282366920938463463374607431768211456", b"{", b"(", b"[", b"\\x", b"\\n", b"b'", b'b"']

# Fixed inputs at every limit the lexer has, each on both sides: integer types, escapes, code
# points, surrogates spelled as UTF-8, underscores, the first column. Each is diffed as a file of
# its own, and the random edits insert them too. Random edits alone miss these (KEEL-111's
# mutation run: a u16 limit off by one, a surrogate range cut short, `\xFF` cut to seven bits).
EDGES = [b"255u8 256u8 127i8 128i8 -128i8 -129i8", b"65535u16 65536u16 32767i16 32768i16 -32768i16",
         b"4294967295u32 4294967296u32 2147483647i32 2147483648i32 -2147483648i32 -2147483649i32",
         b"18446744073709551615u64 18446744073709551616u64 9223372036854775807i64 -9223372036854775808i64",
         b"9223372036854775808i64 -9223372036854775809i64 18446744073709551615usize 0xFFu8 0x100u8",
         b"0b11111111u8 0b100000000u8 0o377u8 0o400u8 0xFFFF_FFFF_FFFF_FFFF 0x1_0000_0000_0000_0000",
         b"1_000 1__000 _1 1_ 0x_F 0xF_ 1_u8 1u_8 0b2 0o8 0xG 1e3 1.5",
         b"b'\\x7F' b'\\x80' b'\\xFF' b'\\x0' b'\\xG0' b'\\u{41}' b'ab' b'' b'\\n' b'\\0'",
         b'"\\u{10FFFF}" "\\u{110000}" "\\u{D7FF}" "\\u{D800}" "\\u{DFFF}" "\\u{E000}" "\\u{}"',
         b'"\\u{1234567}" "\\u{0}" "\\x7F" "\\x80" "\\xFF" "\\q" "\\',
         b"a \xed\x9f\xbf b \xed\xa0\x80 c \xed\xbf\xbf d \xee\x80\x80 e \xf4\x8f\xbf\xbf f \xf4\x90\x80\x80",
         b"\xc0\x80 \xc1\xbf \xc2\x80 \xe0\x80\x80 \xe0\xa0\x80 \xf0\x80\x80\x80 \xf0\x90\x80\x80 \xf8",
         b"let a = 1\n let b = 2\n\tlet c = 3\r\nlet d = 4\n/* x */let e\n// c\n  // d\nf",
         b"x\n*\ny\n+ z\nrequires\nby\n.w\n= v\nelse\n(\n)\n[\n]\n{\n}"]
# The parser's limit (P0006, 256 levels), just past it, in each place nesting recurses (BUG-0071).
EDGES += [b"fn f(x: " + b"& " * 300 + b"u8) {}",
          b"fn f(x: " + b"Option<" * 300 + b"u8" + b">" * 300 + b") {}",
          b"fn f() {\n    match x {\n        " + b"A(" * 300 + b"b" + b")" * 300 + b" => 1\n    }\n}",
          b"".join(b" impl A {\n" for _ in range(300)),
          b"fn f() = " + b"(" * 300 + b"1" + b")" * 300,
          b"fn f() {\n" + b"    if a {\n" * 300 + b"}"]
PIECES += [e for line in EDGES[:14] for e in line.split(b" ")]
# The resolver's every diagnostic and rule (KEEL-113): unknown names with and without a suggestion,
# names defined twice, private and missing items, import cycles, `self`, `result` and `old` out of
# place, shadowed parameters, bare and qualified variants, patterns, generics and their bounds.
RESOLVE_EDGES = [
    # a `use` in a trait or impl defines a name but binds none: never "defined twice" (BUG-0084)
    b"trait S {\n    use std\n    use std\n}\nstruct P { x: u8 }\nimpl P {\n    use std.io\n    use std.io\n}\nuse std\n",
    b"fn f() -> u32 { lenght + 1 }\nfn length() -> u32 = 1\nfn g() = io.println(\"x\")\nfn h() = zzzz",
    b"fn abcd() = 1\nfn g() = abdc", # one transposition: the only suggestion within one edit
    b"fn f() = 1\nfn f() = 2\nstruct S { a: u8, a: u8 }\nenum E { A, A }\nfn g() = f()\nfn k<T, T>() = 0",
    b"use std.vec.{Vec, Vecc, Nope}\nuse std.map.{HashMap}\nuse std.nothing\nuse nosuch.mod\nfn f(v: Vec<u8>) = v",
    b"use std.option.{Option}\nuse std.core\nfn f() = core.Eq\nfn g() = core.nothing",
    b"fn f(self) = 1\nfn g() = self\nfn h() -> u32 = result\nfn i(x: u32) requires old(x) > 0 = x",
    b"fn f(x: u32) -> u32\n    ensures result == old(x)\n{\n    let x = 2\n    var y = x\n    for x in 0..y { y = x }\n    y\n}",
    b"enum S { Open, Shut(u8) }\nfn f(s: S) -> u8 = match s {\n    Open => 0\n    S.Shut(n) => n\n    Nope => 1\n    S.Gone => 2\n    other => 3\n}",
    b"enum S { A, B }\nconst K: u8 = 1\nfn f(x: u8, s: S) -> u8 {\n    let t = S.A\n    let u = S.C\n    match x { K => 0, A => 1, z => z }\n}",
    b"struct P<T: Copy + Ordd, const N: usize> { x: T, y: [T; N] } invariant x == x && self.y.len == N\ntype Q = u8 where self > 0\nimpl<T: Copy> P<T, 3> {\n    fn get(&self) -> T = self.x\n}",
    b"trait Shape {\n    fn area(&self) -> u32\n}\nimpl Shape for Circle {\n    fn area(&self) -> u32 = 1\n}\nstruct Circle { r: u32 }\nfn f(c: Circle) -> Self = c",
    b"fn f() -> bool = forall i in 0..10: i < 10 && exists (j: u32, k: u32): j < k\nfn g() -> bool = forall i in 0..i: true",
    b"test \"a\" {\n    expect(1 == 1)\n}\nfn f() = expect(true)\nfn g() { reveal f\n reveal nope }",
    b"struct Point { x: u8, y: u8 }\nfn f(p: Point) -> u8 = match p { Point { x, y: yy } => x + yy }\nfn g() = Point { x: 1, y: 2 }\nfn h() = Pointt { x: 1 }",
    b"fn f() = Some(None)\nfn g() = Ordering.Less\nfn h() = Less\nfn i() = Ordering.Most\nfn j() = Ok(Err(1))",
    b"fn f( = 1\nfn g() = unknownname",
    b"use std.map.{HashMap, Table}\nuse std.map\nfn f() = map.Table\nfn g() = map.text_hash",
    # An attribute's syntax error silences its item, as the C++ AST holds the attribute in the item;
    # a test's name is its string as written, bytes that are not UTF-8 included.
    b"@export(@)\nfn f() = unknown1\nfn g() = unknown2\ntest \"caf\xe9 \xff\" {\n    expect(true)\n}",
]
# Programs over a std directory of their own, for what the real one has none of: an import cycle,
# modules nested a level, a module that uses one that does not exist. Each is a root file run with
# --std set to a directory holding these modules.


def instance_chain(n):
    """Generic functions g0 to g<n>, each calling the next: instances nested n deep. Lowering
    stops at 32 (kMaxInstanceDepth), so 31 lowers and 32 is T0001 (KEEL-138)."""
    lines = [f"fn g{i}<T>(x: T) -> T = g{i + 1}(x)" for i in range(n)]
    return ("\n".join(lines) + f"\nfn g{n}<T>(x: T) -> T = x\nfn main() -> i32 {{\n    let _ = g0(1u8)\n    0\n}}\n").encode()


# Lowering (KEEL-138): programs that check clean and reach what the repository's programs do not.
HIR_EDGES = [b"fn f(x: u8) -> bool = 0 < x < 5 <= 9\nfn main() -> i32 {\n    var t: u32 = 0\n    for i in 0u32..=3 { t += i }\n    for j in 0u8..4 { t -= 1 }\n    if f(3) { 0 } else { 1 }\n}",
             b"fn g(x: Option<u8>) -> Option<u8> {\n    let y = x?\n    Some(y)\n}\nfn h(r: Result<u8, bool>) -> Result<u8, bool> {\n    let v = r?\n    Ok(v)\n}",
             b"struct P { x: u8, y: bool }\nenum E { A, B(u8), C(P) }\nfn f(e: E) -> u8 = match e { E.A => u8.MAX, E.B(0..=9) => 1, E.B(n) => n, E.C(P { x, y: true }) => x, E.C(_) => i8.MIN as u8 }",
             b"struct Q { lo: u32, hi: u32 }\n    invariant lo <= hi\ntype Small = u8 where self < 10\nfn f(q: Q, s: Small) -> u32 = q.hi - q.lo + s as u32",
             b"fn id<T>(x: T) -> T = x\nstruct W<T> { v: T }\nimpl<T> W<T> {\n    fn get(&self) -> &T = &self.v\n}\nfn main() -> i32 {\n    let w = W { v: id(3u8) }\n    let b = id(true)\n    if *w.get() == 3 && b { 0 } else { 1 }\n}",
             b"spec fn sum(s: seq<u8>) -> int = s.len\nfn f(a: [u8; 4]) -> u8\n    requires forall i in 0..4: a[i] < 10\n    ensures result < 10\n{\n    ghost let s = seq.of(a)\n    assert sum(s + seq.empty()) >= 0\n    a[0]\n}",
             b"@repr(C)\nstruct S { a: u8, b: u32, c: u16 }\nconst N: usize = size_of::<S>()\nconst _ = assert(align_of::<S>() == 4)\nfn f() -> usize = size_of::<[u64; 3]>() + N",
             b"trusted fn f(p: *mut u8, n: usize) -> *mut u8 {\n    var x: u64 = 1\n    asm(\"add {}, 1\", inout(reg) x)\n    p.add(n)\n}\ntest \"a test\" {\n    assert 1 + 1 == 2\n}\nlaw add_zero(x: u8): x + 0 == x",
             instance_chain(31), instance_chain(32),
            ]

# The KIR (KEEL-137): what lowering to it does that the repository's programs do not reach.
KIR_EDGES = [
    # every operand kind, rvalue and terminator: casts, unary and binary operators, slices with
    # each range, lengths, arrays repeated, `&&` and `||` that branch, a call that never returns
    b"fn f(a: &[u8], b: [u8; 4], n: usize) -> u8 {\n    let x = -(n as i64)\n    let s = &a[0..2]\n    let t = &b[1..=2]\n    let r = [0u8; 3]\n    let z = !(x < 0 || n > 3 && a.len > 1)\n    if z { panic(\"no\") }\n    s[0] + t[1] + r[2] + b[n % 4]\n}",
    # compound assignment through projections, `for` with break and continue in nested scopes,
    # a `while` whose body returns, matches on variants, struct patterns and guards
    b"struct P { x: u8, y: u8 }\nenum E { A(P), B(u8, u8), C }\nfn f(e: &E, p: &mut P, v: [u8; 4]) -> u8 {\n    var a = v\n    a[1] += 2\n    p.x *= 3\n    for i in 0u8..4 {\n        let k = i\n        if k == 1 { continue }\n        if k == 3 { break }\n        p.y = k\n    }\n    while true {\n        let q = 1u8\n        return match *e { E.A(P { x, y: 0 }) => x, E.A(r) if r.y > 1 => r.x + q, E.B(m, n) => m + n, _ => q }\n    }\n    0\n}",
    # inline asm in, out and inout; a block's value from a named local; a unit-valued if
    b"trusted fn f(x: u64) -> u64 {\n    var y: u64 = 0\n    var z: u64 = x\n    asm(\"mov {}, {}\", out(reg) y, in(reg) x)\n    asm(\"add {}, 1\", inout(reg) z)\n    let w = { let t = y + z\n t }\n    if w > 0 { y = 1 } else { }\n    w\n}",
]

# What the move check reports (KEEL-137, `--stage own`): a value moved on a loop's earlier
# iteration; two fields moved, the second first, then one used again and their owner after (the
# first field is named: moves.cpp's map orders the paths); a part written after its owner moved; a
# payload moved; and an error in an instance of a generic, which says which instance.
MOVE_EDGES = [
    b"struct N { id: u8 }\nimpl Drop for N { fn drop(&mut self) {} }\nstruct P { a: N, b: N }\nenum E { One(N), Two }\nfn keep(n: N) {}\nfn again(n: N, k: u8) {\n    var i: u8 = 0\n    while i < k { keep(n); i = i + 1 }\n}\nfn part(p: P) {\n    var q = p\n    keep(q.b)\n    keep(q.a)\n    keep(q.a)\n    let w = q\n}\nfn into_part(p: P, n: N) {\n    var q = p\n    let w = q\n    q.a = n\n}\nfn payload(e: E) {\n    match e {\n        One(n) => { keep(n) }\n        Two => {}\n    }\n    let f = e\n}",
    b"struct N { id: u8 }\nimpl Drop for N { fn drop(&mut self) {} }\nfn twice<T>(x: T) -> T {\n    let y = x\n    x\n}\nfn main() -> u8 {\n    let n = twice(N { id: 1 })\n    twice(3u8)\n}",
]

# What the borrow check reports (KEEL-137, `--stage own`): O0002 to O0004 on a field, a whole value,
# through a reference passed on, and on an element, with "it" for the loaned place and its own name;
# O0005 in a field, a payload and a local array; O0006 from the second reference parameter, from a
# local, from a value, through an element of another parameter, and in a generic's instance.
BORROW_EDGES = [
    b'struct P { a: u8, b: u8 }\nfn take(p: P) {}\nfn bump(r: &mut u8) { *r = *r + 1 }\nfn shared_then_mut(p: P) -> u8 {\n    var q = p\n    let r = &q.a\n    let m = &mut q\n    *r\n}\nfn use_under_mut(p: P) -> u8 {\n    var q = p\n    let m = &mut q.a\n    let x = q.a\n    *m = 1\n    x\n}\nfn move_under_shared(p: P) -> u8 {\n    let r = &p\n    take(p)\n    (*r).a\n}\nfn write_under_shared(x: u8) -> u8 {\n    var y = x\n    let r = &y\n    y = 2\n    *r\n}\nfn passed_on(r: &mut u8) -> u8 {\n    let s = &*r\n    bump(r)\n    *s\n}\nfn element(a: [u8; 4], i: usize) -> u8 {\n    var b = a\n    let r = &mut b[0]\n    let x = b[i]\n    *r = x\n    x\n}\n',
    b'struct Holds { r: &u8 }\nenum E { One(&u8), Two }\nfn local_array(x: &u8) -> u8 {\n    let a = [x, x]\n    *a[0]\n}\nfn second(a: &u8, b: &u8) -> &u8 = b\nfn none() -> &u8 {\n    let x: u8 = 1\n    &x\n}\nfn from_local(a: &u8) -> &u8 {\n    let x: u8 = 1\n    &x\n}\nfn str_rest(s: str) -> str = s\nfn keep<T>(a: &T, b: &T) -> &T = b\nfn main() -> u8 {\n    let x: u8 = 1\n    let y: u8 = 2\n    *keep(&x, &y)\n}\n',
    b'struct N { id: u8 }\nimpl Drop for N { fn drop(&mut self) {} }\nfn take(n: N) {}\nfn move_under_shared(n: N) -> u8 {\n    let r = &n\n    take(n)\n    (*r).id\n}\nfn borrow_under_mut(x: u8) -> u8 {\n    var y = x\n    let m = &mut y\n    let s = &y\n    *m = 1\n    *s\n}\nfn other_param(a: &u8, b: &[u8]) -> &u8 = &b[0]\nfn no_param(n: u8) -> &u8 = &n\nfn temp_borrow(a: &[u8; 2]) -> u8 {\n    var c = *a\n    let r = &mut c[1]\n    let t = c[0] + 1\n    *r = t\n    t\n}\n',
]

# The checker's diagnostics and rules (KEEL-136), beyond what the repository's programs reach.
CHECK_EDGES = [b"fn f(x: u32) -> u32 = *x\nfn g(x: &u32) -> u32 = *x",
               b"trusted fn f(p: *u8) -> *u8 = p.add(1, 2)\ntrusted fn g(p: *u8) -> *u8 = p.add(true)",
               b"use std.io\nfn f() = io.nope()\nfn g() = io.printn(1)",
               b"@repr(C)\nenum E {}\n@repr(C)\nenum F { A(u8), B }\n@repr(C)\nstruct G {}\n@repr(C)\nstruct H<T> { x: T }",
               b"fn f() {\n    for i in 5 { }\n    for j in true { }\n}",
               b"struct S<T> { x: T }\nfn f(x: S<3>) {}\nfn g(x: [u8; u8]) {}",
               b"fn f(x: bool) -> u8 = match x { 1..=2 => 0, _ => 1 }\nfn g(x: u8) -> u8 = match x { 9..=2 => 0, 0..=100 => 1 }\nfn h(x: u8) -> u8 = match x { 0..10 => 0, 10..=199 => 1 }",
               b"trait T { struct S {} }\ntrait U {}\nstruct V {}\nimpl U for V { const C: u32 = 1 }",
               b"fn f(s: str) -> bool = !s\nfn g(x: [u8; 2]) -> bool = !x",
               b"struct S {}\nfn f() -> u32 = S + 1\nfn g() -> u32 = u32",
               b"fn f() {\n    let x = []\n}",
               b"fn g<T>(x: T) -> T = x\nfn f() -> u8 = g<u8, u8>(1)\nfn h(x: u8) -> u8 = x\nfn k() -> u8 = h<u8>(1)",
               b"enum E { A, B(u8), C { x: u8 } }\nstruct P { x: u8, y: bool }\nfn f(e: E, p: P) -> u8 {\n    let a = match e { E.A => 0, E.B(1) => 1, E.B(2..=255) => 2 }\n    let b = match p { P { x: 0, y: true } => 0, P { x, y: false } => x, P { z } => 1, P { x, x } => 2 }\n    let c = match e { E.A => 0, E.A => 1, E.B => 2, E.B(_, _) => 3, _ => 4 }\n    a + b + c\n}",
               b"fn f(s: str) -> u8 = match s { \"a\" => 0, \"b\" => 1, \"a\" => 2 }\nfn g(x: i8) -> u8 = match x { -128..=-1 => 0, 1..=127 => 1 }\nfn h(x: (bool, bool)) -> u8 = match x { (true, _) => 0, (_, true) => 1 }\nconst K: u8 = 3\nfn k(x: u8) -> u8 = match x { K => 0, 0..=2 => 1, 4..=255 => 2 }",
               b"fn f(x: Option<Option<bool>>) -> u8 = match x { Some(Some(true)) => 0, None => 1 }\nfn g(x: Result<u8, bool>) -> u8 = match x { Ok(0) => 0, Err(false) => 1, Ok(_) => 2 }\nfn h(x: Option<u8>) -> u8 = match x { Some(n) if n > 3 => n, None => 0 }",
               b"fn f(x: u8) -> bool = forall |i: u8| i == x\nfn g() -> u32 {\n    let s: seq<u8> = seq.empty()\n    let n: int = 3\n    0\n}\nspec fn h(x: int) -> bool = x > 0\nfn k(x: int) -> bool = h(x)",
               b"@nope\nfn f() {}\n@inline\nfn g() {}\n@export(\"main\")\nfn h() {}\n@export(\"_x\")\nfn i() {}\n@export(\"ok\")\n@export(\"ok\")\nfn j() {}\n@export(\"int\")\nfn k() {}\n@section(\"text\")\nfn l() {}\n@section(\".data.x\")\nconst M: u8 = 1",
               b"@packed\nstruct A { x: u8 }\n@repr(C)\n@packed\n@align(8)\nstruct B { x: u8 }\n@align(3)\nstruct C { x: u8 }\n@repr(D)\nstruct D { x: u8 }\n@naked\nfn e() {}\n@panic_handler\nfn p(x: u8) {}\n@bitvector\nspec fn q() -> bool = true",
               b"trait Shape {\n    fn sides(Self&self) -> u8\n}\nstruct Square { side: u32 }\nimpl Shape for Square {\n    fn sides(&self) -> u8 = 4\n}",
               b"fn f() -> u32 {\n    let x = map.nope\n    let y = seq.len\n    let z = set.empty\n    let w = u8.MIN\n    0\n}",
               b"fn f(x: i8) -> u8 = match x { 0..=127 => 0 }\nfn g(x: i64) -> u8 = match x { -5..=5 => 0 }\nextern \"C\" fn h(x: ()) -> u8\n@export(\"k\")\nfn k(x: ()) -> () {}",
               b"extern \"Rust\" fn f(x: str) -> str\nextern \"C\" fn g(x: u8) -> u8 { x }\ntrusted fn h() -> u8\n@naked\ntrusted fn n() -> u8 { 1 }",
              ]

FAKE_STD = {"a.kl": b"use std.b\npub fn fa() -> u32 = b.fb()\nfn hidden() -> u32 = 2\npub enum E { X, Y }\n",
            "b.kl": b"use std.c\nuse std.a.{fa}\npub fn fb() -> u32 = 1\npub fn fa() = 0\n",
            "c.kl": b"use std.b\nuse std.nested.d\npub const K: u32 = 3\n",
            "nested/d.kl": b"use std.a.{E}\npub fn fd() -> E = E.X\nfn f() = std.a\n",
            "e.kl": b"use std.e\nfn own() -> u32 = 1\npub fn g() -> u32 = e.own()\n",
            "x.kl": b"pub enum D { A }\npub enum D { B }\n"}
FAKE_ROOTS = [b"use std.a\nuse std.a.{fa, hidden, E}\nfn f() -> u32 = a.fa() + a.hidden() + a.nope() + fa()\nfn g() = a.E.X\nfn h() = a.E.Z",
              b"use std.c\nuse std.c.{K}\nuse std.cc\nconst K: u32 = 1\nfn f() = c.K + K",
              b"use std.nested.d\nfn f() = d.fd()\nfn g(e: std.a.E) = e",
              # a module's own private items through its own name; an import is not a member
              b"use std.e\nuse std.c.{b}\nuse std.c\nfn f() = e.g() + c.b",
              # BUG-0079: a path on through a name defined twice
              b"use std.x\nfn f(v: x.D.A) = 1\nfn g(v: x.D) = match v {\n    x.D.A => 0\n}"]
# What the parser cares about: keywords where items and statements start, its separators and
# operators, contracts, and the pieces of every construct.
PIECES += [b"Some(", b"None", b"Ok(", b"Self", b"self.", b"use std.vec.{Vec}\n", b"use std.", b".{", b"std.",
           b"x", b"y", b"T", b"<T: Copy>", b"<T, const N: usize>", b"Ordering.", b"Less"]
PIECES += [b"fn ", b"pub ", b"trusted ", b"spec ", b"lemma ", b"law ", b"impl ", b"trait ", b"struct ",
           b"enum ", b"type ", b"use ", b"test ", b"const ", b"extern \"C\" ", b"const _ = assert(",
           b"requires ", b"ensures ", b"decreases ", b"invariant ", b"where ", b"by ", b"let ", b"var ",
           b"ghost ", b"reveal ", b" with fuel ", b"return ", b"break", b"continue", b"while ", b"for ",
           b" in ", b"if ", b"else ", b"match ", b" => ", b"_", b"self", b"&mut ", b" as ", b"::<", b">>",
           b">=", b"<==>", b"==>", b"..=", b"@trigger(", b"forall ", b"exists ", b"old(", b"asm(",
           b"result", b"@export(", b"=", b";", b",", b"?", b":", b"[", b"]", b"\n    ", b"\n}\n"]


def corpus():
    files = []
    for top, dirs, names in os.walk(ROOT):
        dirs[:] = sorted(d for d in dirs if d not in SKIP)
        files += [os.path.join(top, n) for n in sorted(names) if n.endswith(".kl")]
    for c in CORPORA:
        d = os.path.join(ROOT, c)
        if os.path.isdir(d):
            files += [os.path.join(d, n) for n in sorted(os.listdir(d))
                      if os.path.isfile(os.path.join(d, n))]
    return files


def run(cmd, path, *flags):
    r = subprocess.run([*cmd, *flags, path], capture_output=True, check=False)
    if cmd and cmd[-1] in ("--dump-hir", "--dump-kir"):
        return 0, hir_part(r.stdout)
    if len(cmd) > 1 and cmd[1] in ("hir", "kir"):
        return 0, r.stdout
    return r.returncode, r.stdout


# `keel check --dump-hir` prints the HIR, then the diagnostics of the stages after lowering
# (ownership): what `keelc hir` prints is the HIR alone, nothing for a program with errors.
# `--dump-kir` and `keelc kir` the same, for the KIR (KEEL-137).
DIAG_LINE = re.compile(rb"^(error|warning)\[", re.M)


def hir_part(out):
    m = DIAG_LINE.search(out)
    return out if m is None else out[:m.start()]


def mutate(src, rnd):
    for _ in range(rnd.randint(1, 6)):
        op, p = rnd.random(), rnd.randint(0, len(src))
        if op < 0.3:
            src = src[:p] + rnd.choice(PIECES) + src[p:]
        elif op < 0.5:
            src = src[:p] + bytes([rnd.randrange(256)]) + src[p + 1:]
        elif op < 0.65:
            src = src[:p]
        elif op < 0.8:
            q = rnd.randint(0, len(src))
            src = src[:p] + src[q:q + rnd.randint(0, 40)] + src[p:]
        else:
            src = src[:p] + rnd.choice(PIECES) * rnd.randint(1, 30) + src[p:]
    return src


def diff(a):
    files = corpus()
    if a.files:
        files = files[:a.files]
    kept = tempfile.mkdtemp(prefix="lexdiff-")
    bad = []

    # Each program is run on both sides in a pool of threads (each waits on its processes), and the
    # results are taken in order, so what differs is listed as a serial run would list it.
    pool = concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 1)

    def compare_all(items):
        """items: (path, label, remove): each compared; a temporary file that agrees removed."""
        ref_cmd, new_cmd = a.ref_cmd, a.new_cmd
        same = pool.map(lambda it: run(ref_cmd, it[0]) == run(new_cmd, it[0]), items)
        for (path, label, remove), ok in zip(items, list(same)):
            if not ok:
                bad.append(label)
            elif remove:
                os.remove(path)

    compare_all([(f, os.path.relpath(f, ROOT), False) for f in files])
    edges = EDGES + (RESOLVE_EDGES if a.stage in ("resolve", "check", "hir", "kir", "own") else []) + \
        (CHECK_EDGES if a.stage in ("check", "hir", "kir", "own") else []) + \
        (HIR_EDGES if a.stage in ("hir", "kir", "own") else []) + \
        (KIR_EDGES if a.stage in ("kir", "own") else []) + (MOVE_EDGES + BORROW_EDGES if a.stage == "own" else [])
    items = []
    for n, src in enumerate(edges):
        path = os.path.join(kept, f"edge{n}.kl")
        with open(path, "wb") as fh:
            fh.write(src)
        items.append((path, f"edge {n}: {src[:40]!r}", True))
    compare_all(items)
    if a.stage in ("resolve", "check", "own"):
        fake = tempfile.mkdtemp(prefix="lexdiff-std-")
        for name, text in FAKE_STD.items():
            os.makedirs(os.path.dirname(os.path.join(fake, name)), exist_ok=True)
            with open(os.path.join(fake, name), "wb") as fh:
                fh.write(text)
        ref_cmd, new_cmd = a.ref_cmd, a.new_cmd
        a.ref_cmd, a.new_cmd = [a.ref, "--std", fake], [a.new, a.stage, "--std", fake]
        items = []
        for n, src in enumerate(FAKE_ROOTS):
            path = os.path.join(kept, f"fake{n}.kl")
            with open(path, "wb") as fh:
                fh.write(src)
            items.append((path, f"fake std {n}: {src[:40]!r}", True))
        compare_all(items)
        a.ref_cmd, a.new_cmd = ref_cmd, new_cmd
        edges += FAKE_ROOTS
    rnd = random.Random(a.seed)
    items = []
    for i in range(a.mutations):  # made in order, from one generator: the same edits as ever
        path = os.path.join(kept, f"m{i}.kl")
        with open(rnd.choice(files), "rb") as fh:
            src = mutate(fh.read(), rnd)
        with open(path, "wb") as fh:
            fh.write(src)
        items.append((path, path, True))
    compare_all(items)
    pool.shutdown()
    print(f"{len(files)} files, {len(edges)} edges and {a.mutations} mutations (seed {a.seed}): {len(bad)} differ")
    for b in bad[:10]:
        print(f"  differs: {b}")
    return 1 if bad else 0


def bench(a):
    files = corpus()

    # One process per round over the corpus repeated: what is timed is lexing, not starting up.
    args = files * a.repeat

    def best(exe):
        times = []
        for _ in range(a.rounds):
            t = time.perf_counter()
            r = subprocess.run([*exe, "--quiet", *args], capture_output=True, check=False)
            times.append(time.perf_counter() - t)
            if r.returncode not in (0, 1):
                raise SystemExit(f"{exe} exited {r.returncode}: {r.stderr.decode(errors='replace')}")
        return min(times), r.stdout.decode().strip()

    # `keel check --dump-hir` takes one file and has no --quiet: each side runs once per file,
    # and what is compared is the HIR's lines in all.
    def best_each(exe):
        times = []
        lines = 0
        for _ in range(a.rounds):
            lines = 0
            t = time.perf_counter()
            for f in files:
                lines += run(exe, f)[1].count(b"\n")
            times.append(time.perf_counter() - t)
        return min(times), f"{lines} {a.stage.upper()} lines"

    if a.stage in ("hir", "kir"):
        best = best_each

    (ref, ref_out), (new, new_out) = best(a.ref_cmd), best(a.new_cmd)
    if ref_out != new_out:
        print(f"the counts differ: C++ {ref_out!r}, keelc-lex {new_out!r}", file=sys.stderr)
        return 1
    ratio = new / ref if ref > 0 else 0.0
    print(json.dumps({"bench": "selfhost-" + a.stage, "files": len(files), "repeat": a.repeat, "tokens": new_out, "cpp_s": round(ref, 4),
                      "keel_s": round(new, 4), "ratio": round(ratio, 3), "max_ratio": a.max_ratio}))
    if ratio > a.max_ratio:
        what = {"lex": "lexer", "parse": "front end", "resolve": "front end and resolver",
                "check": "front end, resolver and checker",
                "hir": "keel check --dump-hir", "kir": "keel check --dump-kir",
                "own": "front end, checker and KIR lowering"}[a.stage]
        print(f"keelc {a.stage} is {ratio:.2f}x the C++ {what}, over the {a.max_ratio}x gate", file=sys.stderr)
        return 1
    if a.record:
        history = []
        if os.path.exists(a.record):
            with open(a.record, encoding="utf-8") as f:
                history = json.load(f)
        history.append({"date": datetime.date.today().isoformat(), "stage": a.stage, "keel": version([a.keel, "--version"]),
                        "cc": version(["cc", "--version"]),
                        "machine": f"{platform.system()} {platform.machine()}", "files": len(files),
                        "repeat": a.repeat, "tokens": int(new_out.split()[0]), "cpp_s": round(ref, 4),
                        "keel_s": round(new, 4), "ratio": round(new / ref, 4), "max_ratio": a.max_ratio})
        with open(a.record, "w", encoding="utf-8") as f:
            json.dump(history, f, indent=1)
            f.write("\n")
    return 0


def version(cmd):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, check=False)
        return (r.stdout.splitlines() or ["?"])[0].strip()
    except OSError:
        return "?"


def problems(path):
    """What is wrong with the history file, if anything."""
    try:
        with open(path, encoding="utf-8") as f:
            history = json.load(f)
    except (OSError, ValueError) as e:
        return [f"{path}: {e}"]
    if not isinstance(history, list) or not history:
        return [f"{path}: not a list of runs"]
    out = []
    for n, run in enumerate(history):
        where = f"run {n}"
        need = ("date", "keel", "cc", "files", "tokens", "cpp_s", "keel_s", "ratio", "max_ratio")
        if not isinstance(run, dict) or not all(k in run for k in need):
            out.append(f"{where}: needs {', '.join(need)}")
            continue
        if not re.fullmatch(r"\d{4}-\d{2}-\d{2}", str(run["date"])):
            out.append(f"{where}: date is not YYYY-MM-DD")
        elif n > 0 and isinstance(history[n - 1], dict) and str(history[n - 1].get("date", "")) > run["date"]:
            out.append(f"{where}: earlier than the run before it")
        nums = [run[k] for k in ("cpp_s", "keel_s", "ratio", "max_ratio")]
        if not all(isinstance(x, (int, float)) and x > 0 for x in nums):
            out.append(f"{where}: the times and ratios are positive numbers")
            continue
        if abs(run["ratio"] - run["keel_s"] / run["cpp_s"]) > 0.005 * run["ratio"]:
            out.append(f"{where}: ratio is not keel_s / cpp_s")
        if run["ratio"] > run["max_ratio"]:
            out.append(f"{where}: over its gate, so it should not have been recorded")
    return out


def validate(a):
    found = problems(a.file)
    for p in found:
        print(p, file=sys.stderr)
    if not found:
        print(f"{os.path.basename(a.file)} is well formed")
    return 1 if found else 0


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--ref", help="tests/tools/keel_lexdump")
    p.add_argument("--new", help="keelc, as keel build makes it in keelc/")
    p.add_argument("--stage", choices=("lex", "parse", "resolve", "check", "hir", "kir", "own"), default="lex",
                   help="what to compare: `keelc lex` against lexdump, `keelc parse` against frontdump, "
                        "`keelc resolve` against namedump, `keelc check` against typedump, "
                        "`keelc hir` against `keel check --dump-hir`, `keelc kir` against "
                        "`keel check --dump-kir` (--ref: keel), or `keelc own` against owndump")
    p.add_argument("--std", default=os.path.join(ROOT, "std"), help="the std directory, for --stage resolve")
    sub = p.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("diff")
    d.add_argument("--mutations", type=int, default=0)
    d.add_argument("--seed", type=int, default=1)
    d.add_argument("--files", type=int, default=0,
                   help="only the corpus's first N files (0: all), for a quick run such as the control test")
    b = sub.add_parser("bench")
    b.add_argument("--max-ratio", type=float, default=2.0)
    b.add_argument("--rounds", type=int, default=3)
    b.add_argument("--repeat", type=int, default=5)
    b.add_argument("--record", help="append a run within the gate to this history")
    b.add_argument("--keel", default="keel", help="the keel that built keelc-lex, for the record")
    v = sub.add_parser("validate")
    v.add_argument("file")
    a = p.parse_args()
    if a.cmd == "validate":
        return validate(a)
    if not a.ref or not a.new:
        p.error("diff and bench need --ref and --new")
    a.ref_cmd, a.new_cmd = [a.ref], [a.new, a.stage]
    if a.stage in ("resolve", "check", "own"):
        a.ref_cmd, a.new_cmd = [a.ref, "--std", a.std], [a.new, a.stage, "--std", a.std]
    if a.stage in ("hir", "kir"):  # keel's std is its own, embedded: the same std/ keelc reads
        a.ref_cmd, a.new_cmd = [a.ref, "check", f"--dump-{a.stage}"], [a.new, a.stage, "--std", a.std]
    return diff(a) if a.cmd == "diff" else bench(a)


if __name__ == "__main__":
    sys.exit(main())
