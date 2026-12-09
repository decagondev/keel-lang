---
title: std.intern(3)
section: manual
man: "3"
summary: Text interned to small ids, and maps keyed by text, proven.
---

# std.intern(3)

## NAME

std.intern: text interned to small ids, and maps keyed by text, proven

**Available:** W7 (KEEL-128)

## SYNOPSIS

```keel
use std.intern.{Interner, StrMap}
```

## DESCRIPTION

A `str` is a reference, so no struct may hold one (keel-ownership(7) rule 4): there is no `HashMap<str, V>`. Keying by text needs a container that owns the text. std.intern has two:

- **`Interner`** gives each distinct text an id, `0`, `1`, `2` and so on in the order first seen, and keeps the text. The same text always gets the same id, and different texts different ids. So comparing two names is comparing two `u32`s: what a compiler's symbol table wants.
- **`StrMap<V>`** is an `Interner` with a value for each text: `insert` and `get` by `str`, with `V` `Copy` (as std.map(3)'s values are, for now).

All the text lives in one buffer, and an id is a position in it, so neither type moves or frees text while it lives. Neither removes: an interner only grows. An id is a `u32`.

Text is hashed with FNV-1a over its bytes. `impl Hash for str` is that hash, and `impl Eq for str` is byte equality (std.core(3), std.map(3)). Both are for comparing views, never for storing them.

## API

```keel
pub struct Interner
pub spec fn count(&self) -> int
pub spec fn name(&self, i: int) -> seq<u8>
```

The interner's model: how many texts it holds, and text `i` as bytes, for `i` in `0..count()`. Every contract below is stated in it.

```keel
pub fn Interner.new<A: Alloc>(a: &mut A) -> Result<Interner, AllocError>
    ensures match result { Ok(t) => t.count() == 0, Err(_) => true }

pub fn len(&self) -> usize
    ensures result == self.count()
```

An empty interner, and how many texts it holds.

```keel
pub fn get(&self, s: str) -> Option<u32>
    ensures match result {
        Some(id) => id < self.count() && self.name(id) == seq.of(s)
        None => forall i in 0..self.count(): self.name(i) != seq.of(s)
    }
```

`s`'s id, or `None` if it has none. Never allocates.

```keel
pub fn intern<A: Alloc>(&mut self, a: &mut A, s: str) -> Result<u32, AllocError>
    ensures match result {
        Ok(id) => id < self.count() && self.name(id) == seq.of(s) &&
            ((self.count() == old(self.count()) && (forall i in 0..self.count(): self.name(i) == old(self.name(i)))) ||
             (id == old(self.count()) && self.count() == old(self.count()) + 1 &&
              (forall i in 0..old(self.count()): self.name(i) == old(self.name(i)))))
        Err(_) => self.count() == old(self.count()) && (forall i in 0..self.count(): self.name(i) == old(self.name(i)))
    }
```

`s`'s id. A text it already holds keeps its id and nothing changes; a new one gets the next id, `count()` before the call. `Err` only if memory ran out, or the interner already holds `u32.MAX - 1` texts. Then nothing has changed.

```keel
pub fn text(&self, id: u32) -> str
    requires id < self.count()
    ensures seq.of(result) == self.name(id)
```

The text of `id`, borrowed from the interner (keel-ownership(7) rule 5): it lives as long as the borrow of the interner does.

```keel
pub lemma unique(t: &Interner, i: int, j: int)
    requires 0 <= i && i < t.count() && 0 <= j && j < t.count() && i != j
    ensures t.name(i) != t.name(j)
```

No text twice: two ids are two texts. A proof calls it to conclude that two ids of one text are one id, as `if j != i { unique(t, i, j) }` does before `assert j == i`.

```keel
pub struct StrMap<V>
impl<V: Copy> StrMap<V>
pub spec fn count(&self) -> int
pub spec fn key(&self, i: int) -> seq<u8>
pub spec fn value(&self, i: int) -> V
```

The map's model: how many keys, key `i` as bytes, in the order first inserted, and its value. No key is there twice (the keys are an interner's texts).

```keel
pub fn StrMap.new<A: Alloc>(a: &mut A) -> Result<StrMap<V>, AllocError>
    ensures match result { Ok(m) => m.count() == 0, Err(_) => true }

pub fn len(&self) -> usize
    ensures result == self.count()

pub fn get(&self, s: str) -> Option<V>
    ensures match result {
        Some(v) => exists i in 0..self.count(): self.key(i) == seq.of(s) && self.value(i) == v
        None => forall i in 0..self.count(): self.key(i) != seq.of(s)
    }

pub fn insert<A: Alloc>(&mut self, a: &mut A, s: str, v: V) -> Result<u32, AllocError>
    ensures match result {
        Ok(id) => id < self.count() && self.key(id) == seq.of(s) && self.value(id) == v &&
            (self.count() == old(self.count()) || (id == old(self.count()) && self.count() == old(self.count()) + 1)) &&
            (forall i in 0..old(self.count()): i != id ==> self.value(i) == old(self.value(i)))
        Err(_) => self.count() == old(self.count()) &&
            (forall i in 0..self.count(): self.value(i) == old(self.value(i)))
    }
    ensures forall i in 0..old(self.count()): self.key(i) == old(self.key(i))
```

How many keys; the value of `s`; and `s` mapped to `v`, returning `s`'s id: a new key goes at the end, a key already there gets `v`, and every other key keeps its value. `Err` as for `intern`; then no value has changed.

## WHAT IS PROVEN

Each function's contract, and the interner's invariant, which every function keeps:

- **The model.** Text `i` is bytes `lo` to `hi` of its span, in the one buffer, and each span begins and ends at a character boundary, so `text` can view it as a `str`.
- **Distinct texts.** No two ids have the same text.
- **Hashes.** Each span records its text's hash, FNV-1a over its bytes.
- **Chains.** `heads` maps a hash to the newest id with that hash, and every id links to the one before it with the same hash, or to none. No id with that hash lies between the two. So `get` walks one chain downwards, and when it reaches the end it has seen every id whose text could be `s`: equal texts have equal hashes. That is why `None` means no id has it, not just "not found".

Growing keeps all of it: bytes added at the buffer's end change no text, and a new span at the end, linked to its hash's old head and made the new head, keeps every chain whole.

`StrMap` keeps its values in step with its keys: one value per key.

## EXAMPLES

<!-- test: run W7 -->
```keel
use std.alloc.{AllocError, SysAlloc}
use std.intern.{Interner}
use std.io

fn main() {
    var a = SysAlloc.new()
    let made: Result<Interner, AllocError> = Interner.new(&mut a)
    match made {
        Ok(t) => {
            var names = t
            let x = names.intern(&mut a, "x")
            let _ = names.intern(&mut a, "y")
            let again = names.intern(&mut a, "x")
            let same = x.is_ok() && again.is_ok() && x.unwrap_or(0) == again.unwrap_or(1)
            if same { io.println("same id") }
            io.print_u64(names.len() as u64)
            io.println("")
        }
        Err(_) => {}
    }
}
```

prints `same id` and `2`: two texts, `"x"` interned twice under one id.

## SEE ALSO

std.map(3), std.str(3), std.core(3), keel-ownership(7)
