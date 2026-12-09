---
title: Benchmarks
section: living
summary: Keel against hand-written C on the same algorithms, and the ratio over time.
---

# Benchmarks

Keel compiles to C, so the question is how close its C comes to C written by hand (KEEL-061). Each directory here is one benchmark: a Keel program, `<name>.kl`, and the same algorithm written by hand in C, `<name>.c`. Some benchmarks have a further C reference: `sort/qsort.c` uses C's own `qsort`, the library C comes with.

| Benchmark | Keel | The work |
|---|---|---|
| `sort` | std.slice's `sort`, the proven heap sort | 2^18 pseudo-random `u32`s, 20 times; against the same heap sort in C, and against `qsort` |
| `insertion` | std.slice's `insertion_sort` | 2^17 arrays of 32 `u32`s |
| `search` | std.slice's `binary_search` | 2^23 lookups in 2^18 sorted `u32`s |
| `ring` | a bounded FIFO with a struct invariant, as in examples/ring.kl | 2^25 pseudo-random pushes and pops |
| `parse` | a decimal parser that refuses numbers that do not fit a `u32` | 1 MiB of digits and spaces, 128 times |
| `hashmap` | std.map's `HashMap<u64, u64>`, grown from 8 slots (KEEL-095); the C is the same algorithm | 40 000 inserts and 2^24 lookups |

## How a benchmark is fair

- **The Keel program is proven,** as `keel build` requires: no run-time checks are left in it, and none are in the C.
- **The same data.** Both sides use one generator, xorshift64, from the same seed.
- **The same work.** Every program prints one checksum of its results, and all of a benchmark's programs must print the same one. `ctest -R bench/checksums` checks this in every build.
- **The same compiler and level.** `keel build --release` compiles its C with `cc -O2`; the C is compiled with `$CC -std=c11 -O2`.

## Running them

```sh
tools/ci/lane.sh bench                          # both measures, fails above 5%
python3 bench/run.py --cpu 1 --runs 21          # CPU time, pinned to CPU 1
python3 bench/run.py --measure instructions     # instructions executed, by cachegrind
python3 bench/run.py --only sort --record       # and add the run to history.json
```

There are two measures:

- **CPU time** is the fastest of `--runs` runs of each program, run interleaved so drift hits every program alike. Noise only ever adds time, so the fastest run is the steadiest estimate.
- **Instructions executed**, counted by cachegrind, are exact and the same on every machine and every run. They measure the code keel generates, though not cache or branch behaviour.

The ratio is Keel's cost over C's: below 1, Keel is faster.

## The gate

Keel must be within 5% of C on every benchmark (ratio at most 1.05). On x86-64, time runs build both sides with the JCC-erratum padding (`-Wa,-mbranches-within-32B-boundaries`), so that where a jump lands doesn't decide the ratio (BUG-0072, docs/architecture/09-codegen.md).

- **Locally,** `tools/ci/lane.sh bench` fails above 1.05 on either measure. Run it on a quiet machine, pinned with `BENCH_CPU`.
- **In nightly CI,** the job `bench` runs the same lane with `BENCH_MAX_RATIO=1.15`. Shared runners are noisy, so it reports, uploads its results and fails only beyond 15%.

## The trend

`bench/history.json` keeps one point per recorded run: the date, keel's version, the C compiler, the measure, and every ratio. `--record` adds a point only for a run that passes the gate, and `ctest -R bench/history` checks the file. The site's [benchmarks page](../bench.html) charts it.

Record a point when a change could move the numbers, such as a change to the C backend or to std, and commit it with the change.
