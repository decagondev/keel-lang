---
title: Runtime and Standard Library
section: architecture
summary: The tiny C runtime shim and the layered, verified standard library.
---

# Runtime and Standard Library

## 1. `rt/`: the only hand-written C

`rt/keel_rt.c` is under 300 lines:

- `_start` glue for freestanding targets (hosted targets use the C `main`).
- `keel_panic(msg, file, line)`: prints if an output sink exists, then calls `abort` or halts.
- `memcpy`, `memset`, `memmove`, `memcmp` for freestanding targets (compilers emit calls to them).
- Hosted I/O shims (`keel_write(fd, ptr, len)`) wrapping the platform calls.

**`rt/` is verified with CBMC** in CI (bounded model checking of every function for memory safety and the specified behaviour). This is "proofs as early as possible" applied to the C we cannot avoid.

## 2. Standard library layers

```mermaid
flowchart BT
    core["std.core: primitives, Ordering, Copy, Drop, Ord, Eq, MIN/MAX"]
    option["std.option"]
    result["std.result"]
    num["std.num: checked, wrapping, saturating, trunc, bits"]
    slice["std.slice: search, sort, fill, copy (verified)"]
    mem["std.mem: swap, replace, take"]
    seqs["std.spec: seq, set, map lemmas (ghost only)"]
    alloc["std.alloc: Alloc trait, BumpAlloc, PageAlloc (trusted core)"]
    box["std.box"]
    vec["std.vec"]
    hmap["std.map: HashMap, Hash (verified)"]
    fs["std.fs: read_file, write_file (hosted)"]
    str["std.str: UTF-8 views, parse_u32 ..."]
    io["std.io: print, read (hosted only)"]
    mmio["std.mmio: Reg~T~ (freestanding)"]
    option --> core
    result --> core
    num --> core
    slice --> core
    slice --> option
    mem --> core
    seqs --> core
    alloc --> core
    box --> alloc
    vec --> alloc
    vec --> slice
    hmap --> vec
    fs --> vec
    hmap --> num
    str --> slice
    io --> str
    mmio --> core
```

| Layer | Available on | Trusted lines (target) |
|---|---|---|
| `core, option, result, num, slice, mem, spec` | everywhere | 0 |
| `alloc, box, vec` | everywhere (needs an allocator) | ≤ 300 |
| `map` | everywhere (needs an allocator) | 0 |
| `fs` | hosted | its calls to the runtime's five `keel_fs_*` functions |
| `str` | everywhere | 0 |
| `io` | hosted | ≤ 50 (wraps `rt`) |
| `mmio` | freestanding | ≤ 50 |

The prelude imported into every module is `std.core`, `std.option` and `std.result`.

## 3. Every std function has a contract

The std library is the main showcase of the language. Each public function has `requires` and `ensures` clauses, and the man pages in `manual/std.*.3.md` show them. Users rely on the contracts and never need to read the bodies.

```keel
pub fn swap<T>(a: &mut T, b: &mut T)
    ensures *a == old(*b) && *b == old(*a)
```

## 4. Allocation is a capability

There is no global allocator. Functions that allocate take one:

```keel
fn load<A: Alloc>(alloc: &mut A, n: usize) -> Result<Vec<u8>, AllocError>
```

The signature says the function allocates. Kernels choose their allocator at boot. Allocation failure is a `Result`, never an abort.

## As built (KEEL-054, KEEL-094)

- **`rt/keel_rt.h`, `rt/keel_rt.c`** (128 lines together; the budget is 300):
  - `keel_write` retries short writes and `EINTR`, and gives up quietly on a closed pipe
  - `keel_panic` writes to stderr and exits 101
  - the seven W1 `std.io` functions, with decimal conversion written out, `INT64_MIN` included
  - `main`, which calls the generated `keel_program_main`

  It compiles warning-free with `-Wall -Wextra -pedantic` on gcc and clang. The compiler embeds both files at build time (`cgen::runtime_header`, `runtime_source`), so `keel build` needs no install path.
- **std.io in W1** is built into the compiler (std.io(3)): `print`, `println`, `eprintln`, `print_u64`, `println_u64`, `print_i64`, `println_i64`, after `use std.io`. The type checker knows their signatures (T0001 for a wrong argument, T0004 with the keel-modules(7) suggestion rule for an unknown name), lowering makes them HIR `Builtin` nodes, the prover gives them no precondition, and the C backend calls `keel_std_io_<name>`. Once modules arrive (KEEL-025), `std/io.kl` declares the same functions in Keel over a `trusted extern`.

## As built: std.alloc, std.vec, std.box (KEEL-074)

- **std.alloc** is plain Keel: the trait `Alloc`, which only std implements in W4; `SysAlloc`, the hosted program's `malloc` and `free`; and `AllocError`.
- **std.vec and std.box** declare `trusted struct Vec<T> {}` and `trusted struct Box<T> {}`, and their functions as bodyless `trusted fn`s with contracts. The compiler supplies the rest:
  - their models in proofs (architecture 07 section 23);
  - their C, written per instance, plus `<stdlib.h>` in `keel_rt.h` (architecture 09 section 14);
  - their drops (architecture 06 section 12).
- **Memory goes back when its owner is dropped.** Nothing is freed by hand, so nothing is freed twice or never. In W4 every allocator is SysAlloc, and a Vec's or Box's memory always came from it. `BumpAlloc` waits for a sound way to tie memory to its arena: a Vec does not borrow its allocator, so a bump arena over a borrowed buffer could die first.

## As built: std.num and std.mem (KEEL-091)

- **std.num** is generic over `T: Int` (05 section 7g) and proven per instance, with no trusted code: 1683 obligations in `must_pass/num.kl` and `num-signed.kl`, which use every function at all ten integer types.
- **Checked multiply** stands on one lemma, `div_le` (`a <= m / b` exactly when `a * b <= m`), applied per sign case: the solver does not find that nonlinear fact itself.
- **Truncation** goes through a u64 bit pattern. The bit counts halve that pattern in loops whose invariants relate it to the spec functions `bit_len`, `trailing` and `ones` of `pattern(x)`.
- **Bounds near 2^64** need `two_to(62)` and `two_to(63)`, which fuel 1 cannot reach. A lemma (`two_to_63`, `reveal two_to with fuel 64`) states them and is called where needed. A law would not do: a law without `pub` is a fact nowhere.
- **std.mem** is three functions in Keel, written with the refill rule (06 section 13).
- **Not in W4:** `take` waits for `Default`, and `size_of`/`align_of` for layout (W5).
- **Backend:** instances at unsigned types contain `x >= 0`, which cgen folds (09 section 15).

## As built: std.slice (KEEL-092)

- **Generic over `T: Ord` (or `Eq`, or `Copy`)** and proven per instance: `must_pass/slice.kl` and `slice-structs.kl` prove 711 obligations at `u32`, `i64`, a struct ordered by one field, and a struct with a Drop.
- **The model is std.slice's own.** `le` is `cmp != Greater`, `sorted` is pairwise and fires on `le(a[i], a[j])`, and `count` and `is_permutation` are generic versions of std.spec's integer ones.
- **Order needs a fourth law.** std.core's Ord gained `transitive_le`. "At most" is not transitive from the other laws: they say nothing about two elements that compare `Equal` without being `==`.
- **Insertion sort** is an outer loop over `insert`. `insert`'s inner loop moves one element left by swaps, and four lemmas (`stepped_prefix`, `stepped_tail`, `stepped_cross`, `joined`) carry its invariants.
- **Heap sort** is `sift_down` with a "heap but at `i`" invariant (`heap_but`, with its bridge from `i`'s children to `i`'s parent). `heap_upto` shows the top is the largest. The sort phase relates every element before the sorted suffix to every element in it, through sift_down's "every element is one of the old ones" (an `exists`).
- **Permutation** is by counts. `count_swap` gives how one swap changes every count, by induction, and `swap_perm` makes it a permutation.
- **Small lemmas keep each proof's context small.** At struct types every element is a handle with fields, and one large function timed out where its parts take under 100 ms.
- **Benchmarks** (KEEL-061, bench/): `sort`, `insertion_sort` and `binary_search` against the same algorithms in C, and `sort` against C's `qsort`, within 5% (09-codegen.md section 23).

## As built: std.map (KEEL-095)

Since KEEL-132 this is the map's private index, `Table<K, V>` (next section).


- **A table of slots in a `Vec<Slot<K, V>>`:** `Empty`, `Removed` (a tombstone) or `Full(k, v, h)`, where `h` is the key's home in this table. The model is a fold over the slots, `model(s, n)`, into a spec `map<K, V>`. `view()` is `model` of all of them.
- **The invariant** is one spec fn, `table(slots, used, filled)`:
  - `unique`: no key in two slots;
  - `probed`: every slot from a key's recorded home to its own slot is not empty, stated over pairs of slots with `@trigger(s[i])` and `@trigger(s[j])`;
  - `homed`: each recorded home is `home(k, n)`, defined as `num.rem(k.hash(), n)`;
  - `used`: the model's key count, fewer than the slots, so a new key always finds a free slot.
- **Lemmas over sequences.** Each write to the table is a lemma pair:
  - the model after it: `placed`, `replaced`, `cleared`;
  - the invariant after it: `keeps_unique`, `keeps_probed`, `keeps_homed`, `revalued_*`, `tombstoned_*`.

  Each takes the updated sequence `t` with `updated(s, t, i, x)`, its element-wise relation to `s`, rather than writing `s.update(i, x)`, which is a fresh sequence each time. Induction lemmas `absent`, `present`, `none_hold`, `counted` and `all_full` connect slots to the model. `all_full` is how `free_slot` proves that a table with fewer keys than slots has a free slot.
- **`%` stays out of the proofs.** `home_of` alone reveals `num.rem`. Everywhere else a home is a value, and the probe-path lemmas see only the recorded integers (BUG-0062).
- **Searches are `&self` loops** (`find`, `free_slot`) with a per-slot invariant: every slot that holds the key, or is free, is at least `d` steps from home. The `&mut self` methods write once, outside any loop, and apply the lemmas.
- **Growing** builds a table of twice the slots (`with_slots`, which ensures `table` for its result: BUG-0063) and `place`s each full slot's key into it. The loop carries `b.view() == model(s, i)` and `table(b…)`. A size past `usize.MAX / 2` is `Err`.
- **Hash** is std.map's trait. Its law `identity` makes `same` be `==`, which the search relies on in both directions. Its impls for the integers and `bool` have `=` bodies, because a block-bodied method cannot be used in specs: `fib(x)`, a wrapping multiply, and `twos` for the signed types.
- **Cost:** about 250 obligations for each `HashMap<K, V>` instance, about 3 s per instance at 2 workers. The slowest single obligation takes 0.6 s (`keeps_unique`), and all are stable under 8 seeds. The proof corpus's map files have their own cache, determinism and replay ktests.
- **Benchmark:** bench/hashmap is std.map against the same algorithm in C, ratio 0.96 at first measurement (09-codegen.md section 23).

## As built: std.map with owned values (KEEL-132)

- **Dense values, an index of positions.** `HashMap<K: Hash + Copy, V>` is `{index: Table<K, usize>, keys: Vec<K>, vals: Vec<V>}`. `Table` is KEEL-095's map above, unchanged but private and kept for `Copy` values: it maps a key to its position. A value lives in `vals`, so `get` can lend it (`Some(self.vals.get(i))`) without binding a payload by reference, which keel cannot do (O0007; KEEL-135).
- **The model** is `pairs(keys, vals, n)`, a fold over positions: key `i` mapped to value `i`. The invariant, `indexed(index.view(), keys, vals)`, says the index maps each key to its position and holds no other key (`forall (k: K)`). Distinct keys follow from it (`indexed_distinct`).
- **Lemmas by induction over positions:** `missing`, `found`, `counted_pairs` and `prefix` connect positions to the model; `revalued_at` is a value replaced, `appended` a pair pushed, and `relabel` with `swapped` is a remove: the last pair moves into the removed one's position. Each path that changes the index has a lemma of its own for the invariant (`indexed_pushed`, split by clause, and `indexed_swapped`), so no query carries the whole invariant twice.
- **Insert** looks the key up; an existing one gets its value by `Vec.replace`, a new trusted function that moves the old one out. A new key is pushed to `vals`, then `keys`, then the index, and each failure undoes the steps before it, so an `Err` changes nothing (the value is dropped, as `push` drops it). **Remove** points the index at the last key's new position (`Table.set_value`, which never allocates), moves the last key and value into the removed position, and removes the key.
- **Lookup reads the slot once.** `Table.get` returns the value from inside its probe loop, rather than `find`'s position and then a second read. That took the benchmark from 1.16 to 0.94 instructions against C.
- **Growing** moves only the index's slots: the values never move while their key stays.
- **Benchmark:** hashmap.c now has the same layout (dense arrays, an index of positions, the same two lookups on an insert), so the comparison stays like for like.

## As built: std.intern (KEEL-128)

- **Text as keys without storing a `str`.** A `str` is second-class, so `HashMap<str, V>` stays O0005. `Interner` owns the text instead: one `StrBuf`, a `Vec<Span>` and a `HashMap<u64, u32>`. A span is `{lo, hi, hash, prev}`: where the text is, its FNV-1a hash, and one more than the previous id with that hash (0 for none). The map holds each hash's newest id.
- **The invariant** is `chained`, five predicates in the module, so they unfold one level where they are named: `placed` (each span in the buffer, at character boundaries, with its text's hash), `linked`, `gapless` (no id with a span's hash between it and its link), `headed`, and `distinct`. Only `placed` and `distinct` mention bytes. The chain facts are about integers, so they are cheap under quantifiers.
- **`get` walks one chain down** from the head, `decreases cur`, with the invariant that no id at or above `cur` with the hash holds the text. At the end that covers every id with the hash, and `others` (a text equal to `t` has `t`'s hash) covers the rest, so `None` means absent.
- **`intern` appends in three steps,** each of which can fail: the bytes (harmless, since no span reaches them), the span (dropped again if the head can't be written), and the head. `padded` (bytes after the end change no text, and begin at a boundary, since a nonempty `str`'s first byte is never a continuation byte) and `added` (a new span at the end, linked to the old head) carry the invariant across, each split into a lemma per predicate with generalized parameters (`c` for `b + t`), which keeps every query small.
- **`text`** slices the buffer's `as_str()` at the span; the boundaries come from `placed`, so V0016 holds with nothing trusted.
- **`StrMap<V>`** is an `Interner` and a `Vec<V>`, one value per id.
- **Cost:** about 400 obligations, stable under 3 seeds. BUG-0074's workaround (`let _ = r.is_ok()`) is needed after each fallible push.

## As built: files, arguments and numbers (KEEL-110)

- **std.fs** is Keel over five runtime functions in `rt/keel_rt.c`:
  - **The functions:** `keel_fs_open`, `keel_fs_size`, `keel_fs_read`, `keel_fs_write` and `keel_fs_close`.
  - **Their results:** each returns a descriptor or a count, or `-1` (no such file), `-2` (refused) or `-3` (anything else).
  - **Paths:** the C copies a path into a 4 KiB stack buffer, refusing one with a NUL in it, so the runtime still allocates nothing for files.
  - **Reading** gets a regular file's size first, then makes at most that many bytes of reads, in 4 KiB chunks. The loop's `decreases` is the bytes left.
  - **Counts from C are checked again in Keel** (`got > want`): the calls sit in trusted blocks, so their `ensures` do not reach the proof (keel-trusted(7) TRUSTED BLOCKS), and a wrong count from C must not become an out-of-bounds read.
- **Entry points.** `keel_program_main` stays `void(void)`, so a program with `fn main()` compiles as before. For the two new forms (keel-functions(7) ENTRY POINT), cgen's `entry_point` emits a body:
  - for `fn main() -> i32`, `keel_exit(main())`;
  - for `fn main(args: &[str]) -> i32`, a call to `keel_args`, which builds the `keel_str` array from the argc and argv that C's `main` saved, after checking each with the same UTF-8 rule as std.str's `utf8`.

  The array is the runtime's one allocation, never freed.
- **`StrBuf.push_u64` and `push_i64`** write the digits from the end of a 20-byte buffer (`digits_into`), then append them with one `push_str`, so a failure changes nothing. The loop invariant states the digits element by element, with no slice of `buf`:
  - `decimal(m)` is a prefix of `decimal(n)`;
  - `buf[i + j]` is `decimal(n)[decimal(m).len + j]`.

  It is stepped by the lemma `digit_split`, and `buf[i..20]` is compared with `decimal(n)` once, after the loop. A slice of an array is a fresh sequence each time the array is written, so an invariant over the slice cost an extensional proof at every step: 1.35 s under load, where now it is 0.4 s. `m < pow10(i)` proves the buffer never runs out, and leaves room for a `-` when `n <= 2^63`.
