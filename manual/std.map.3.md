---
title: std.map(3)
section: manual
man: "3"
summary: A verified hash map, proven against a spec map<K, V>.
---

# std.map(3)

## NAME

std.map: a verified hash map, proven against a spec `map<K, V>`

**Available:** W6 (KEEL-095)

## SYNOPSIS

```keel
use std.map.{HashMap, Hash}
use std.alloc.{SysAlloc}
```

## DESCRIPTION

`HashMap<K, V>` keeps its values in a dense `Vec<V>`, in the order they were inserted, its keys in a `Vec<K>` beside them, and an *index*: a table of slots that maps each key to its position, with open addressing and linear probing (KEEL-132):

- **A key's place in the index** is its *home* slot, `k.hash() % capacity`, or the first slot after it that was free. After the last slot comes slot 0. Each full slot records its key's home, so the proofs about probe paths never reason about `%`.
- **Removing a key leaves a tombstone in the index,** so the keys after it on the same probe path can still be found. Its value is taken out, and the last value moves into its place, so the values stay dense.
- **The index grows when it fills.** When live keys and tombstones would take more than three quarters of it, `insert` moves the keys to a table twice as large, without the tombstones. Every key's home is computed again for the new size. The values do not move.

Every function is proven against the map's model, `m.view()`, a spec `map<K, V>` (std.spec(3)). So a caller reasons about a `HashMap` as about the mathematical map: after `m.insert(a, 3, 7)`, `m.view()[3] == 7`. Nothing in std.map is trusted. It is built on std.vec(3).

**Keys are `Copy`:** integers, `bool`, and structs and enums of them. **Values may own memory** (KEEL-132): a `Vec`, a `StrBuf`, a `Box`. `insert` moves a value in, and gives back the one it replaces; `remove` moves the value out; `get` lends it, as an `Option<&V>` that borrows the map. The map drops the values it still holds when it is dropped. A `str` can be neither a key nor a value, since no struct holds one (keel-ownership(7) rule 4): std.intern(3) keys by text.

## THE HASH TRAIT

```keel
pub trait Hash {
    fn hash(&self) -> u64
    fn same(&self, other: &Self) -> bool

    law identity(a: Self, b: Self): a.same(&b) == (a == b)
}
```

- **`hash`** is any function of the key. A poor one makes the map slower, never wrong.
- **`same` is how the map compares keys,** and its law says it is identity, `==` in a contract (keel-generics(7) OPERATORS AND EQUALITY). That is what lets the map's model be a `map<K, V>` with exact contracts. A key type whose equality ignores part of the value (case-insensitive text, say) cannot implement `Hash`.
- **std.map implements `Hash`** for every integer type, `bool` and `str`. The integers hash by Fibonacci hashing of their bits, a wrapping multiply by 2^64 / φ; a signed one's bits are its two's complement. A `str` hashes by FNV-1a over its bytes (KEEL-128): `text_hash(s)`, whose contract is `result == fnv(seq.of(s), s.len)`, with `pub spec fn fnv(b: seq<u8>, n: int) -> u64` the hash of `b`'s first `n` bytes. A `HashMap<str, V>` cannot exist, since no struct holds a `str` (keel-ownership(7) rule 4): the impl is for hashing views, as std.intern(3) does with the text it owns.
- **`hash` and `same` have `=` bodies** in an impl, so the proofs can see them (keel-functions(7)). A method with a block body cannot be used in the map's specs.
- **Your own type** can implement `Hash` in its own module (keel-generics(7) IMPLS):

```keel
struct Point { x: u32, y: u32 }

impl Hash for Point {
    fn hash(&self) -> u64 = (self.x as u64) * 1000003 + self.y as u64
    fn same(&self, other: &Self) -> bool = self.x == other.x && self.y == other.y
}
```

The law is proven for each impl, as every law is: an impl whose `same` ignores a field is `T0020`.

## API

```keel
pub struct HashMap<K: Hash + Copy, V>
impl<K: Hash + Copy, V> HashMap<K, V>
pub spec fn view(&self) -> map<K, V>
```

The map's model, which every contract below is stated in. `K: Hash + Copy` is a bound on the struct itself (keel-generics(7) BOUNDS): its invariant hashes its keys, and its index holds copies of them. `V` has no bound.

```keel
pub fn HashMap.new<A: Alloc>(a: &mut A) -> Result<HashMap<K, V>, AllocError>
    ensures match result { Ok(m) => m.view() == map.empty(), Err(_) => true }
```

An empty map with a table of 8 slots.

```keel
pub fn len(&self) -> usize
    ensures result == self.view().len
```

How many keys the map holds.

```keel
pub fn contains(&self, k: K) -> bool
    ensures result == self.view().contains(k)

pub fn get(&self, k: K) -> Option<&V>
    ensures match result {
        Some(v) => self.view().contains(k) && *v == self.view()[k]
        None => !self.view().contains(k)
    }
```

Whether `k` is a key, and its value, lent: the result borrows the map (keel-ownership(7) rule 5), so the map cannot change while it is used. For a `Copy` value, `*v` copies it out.

```keel
pub fn insert<A: Alloc>(&mut self, a: &mut A, k: K, v: V) -> Result<Option<V>, AllocError>
    ensures match result {
        Ok(Some(old_v)) => old(self.view()).contains(k) && old_v == old(self.view())[k] &&
            self.view() == old(self.view()).insert(k, v)
        Ok(None) => !old(self.view()).contains(k) && self.view() == old(self.view()).insert(k, v)
        Err(_) => self.view() == old(self.view())
    }
```

`k` mapped to `v`, which moves into the map. The result is the value `k` had, if it had one, moved out to the caller. `Err` only if memory ran out: for the index to grow, or for the key or the value. Then the map has not changed, and `v` has been dropped (as std.vec(3)'s `push` drops what it cannot hold).

```keel
pub fn remove(&mut self, k: K) -> Option<V>
    ensures match result {
        Some(v) => old(self.view()).contains(k) && v == old(self.view())[k]
        None => !old(self.view()).contains(k)
    }
    ensures self.view() == old(self.view()).remove(k)
```

`k` and its value removed, and the value moved out to the caller. Removing never allocates.

## WHAT IS PROVEN

Each function's contract, and the map's invariant, which every function keeps:

- **The model.** `view()` is the keys with their values, position by position: the key at position `i` maps to the value at position `i`.
- **The index.** It maps each key to its position, and holds no other key: so no key is at two positions.
- **Homes.** Each full slot of the index records its key's `k.hash() % capacity`.
- **Probe paths.** Every slot from a key's home up to the key's own slot is in use or a tombstone, never empty. So a search from the home that reaches an empty slot has seen every place the key could be.
- **`len`** is the number of keys, fewer than the index's slots. So a key that is not there always has a free slot on its path.

Growing is proven too: the new index maps every key to the position it had. Removing moves the last value into the removed one's position, and the index is told.

## EXAMPLES

<!-- test: check W6 -->
```keel
use std.map.{HashMap}
use std.alloc.{AllocError, SysAlloc}

/// How many times each byte occurs, and how many distinct bytes there are.
fn distinct(text: &[u8]) -> usize {
    var heap = SysAlloc.new()
    let made: Result<HashMap<u8, u64>, AllocError> = HashMap.new(&mut heap)
    match made {
        Ok(m) => {
            var counts = m
            for i in 0..text.len {
                let n = match counts.get(text[i]) {
                    Some(c) => *c
                    None => 0
                }
                if n < u64.MAX { let _ = counts.insert(&mut heap, text[i], n + 1) }
            }
            counts.len()
        }
        Err(_) => 0
    }
}
```

Values that own memory: a list of words per length, each a `Vec` moved into the map, appended to by taking it out and putting it back, and dropped with the map.

<!-- test: run W7 -->
```keel
use std.map.{HashMap}
use std.vec.{Vec}
use std.alloc.{AllocError, SysAlloc}
use std.io

fn main() {
    var a = SysAlloc.new()
    let made: Result<HashMap<u64, Vec<u8>>, AllocError> = HashMap.new(&mut a)
    match made {
        Ok(m) => {
            var by_len = m
            let words = [3, 5, 3, 4, 5, 3]
            for i in 0..words.len {
                let n = words[i] as u64
                var list: Vec<u8> = match by_len.remove(n) {
                    Some(l) => l
                    None => Vec.new()
                }
                let _ = list.push(&mut a, i as u8)
                let _ = by_len.insert(&mut a, n, list)
            }
            match by_len.get(3) {
                Some(l) => io.println_u64(l.len() as u64)
                None => {}
            }
            io.println_u64(by_len.len() as u64)
        }
        Err(_) => {}
    }
}
```

prints `3` (three words of length 3) and `3` (three lengths). The lists are dropped with the map.

## SEE ALSO

[std.spec(3)](std.spec.3.md), [std.vec(3)](std.vec.3.md), [std.core(3)](std.core.3.md), [keel-generics(7)](keel-generics.7.md)
