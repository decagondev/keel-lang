---
title: "KEEL-061: Benchmark suite vs C"
section: tickets
summary: "bench/ with Keel and hand-written C versions of the same algorithms; track ratio over time."
---

# KEEL-061: Benchmark suite vs C

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.3 Assurance and agents |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-057](KEEL-057-c-backend-structs-enums-match.md) |
| Status | Done |

## Summary

bench/ with Keel and hand-written C versions of the same algorithms; track ratio over time.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Benchmarks: sort, search, ring buffer, parser, hash map. Sort and search are std.slice's `sort` (heap sort), `insertion_sort` and `binary_search` against C's `qsort` and a hand-written binary search: KEEL-092 deferred its benchmarks here, as decided with the project lead
- [x] Harness and report
- [x] CI trend chart in site
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Keel within 5% of C on every benchmark
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done on 2026-11-26. The three design choices were the project lead's:
- the trend is a committed bench/history.json;
- the 5% gate is local, with nightly CI reporting and failing only beyond 15%;
- the hash table is the benchmark's own, written in Keel and in C.

- **bench/**: six proven Keel programs, each with the same algorithm in C: sort, insertion, search, ring, parse and hashmap, plus sort against `qsort`. Each pair prints one checksum, checked in every build (`bench/checksums`).
- **bench/run.py** measures CPU time and instructions executed, reports Keel / C, gates on `--max-ratio`, and records passing runs. `regress/bench/harness.ktest` tests it on fixture benchmarks.
- **`tools/ci/lane.sh bench`** and a nightly `bench` job run it. The site's Benchmarks page charts the history.
- **A backend fix the first measurement asked for.** Generated functions are now `static` (`KEEL_FN`), so GCC inlines them as it does hand-written C. The hash table went from 27% more instructions than C to 0.4% more (CG-005).
- **Acceptance:**
  - every benchmark within 2.2% of its C in instructions;
  - within 5% in CPU time in the recorded run;
  - sort against `qsort` at 0.80 in instructions.
- **Timing on the shared sandbox varies about ±5%**, so instruction counts are the steady measure there. On a quiet machine pinned with `BENCH_CPU`, the timing gate is meaningful.
- **Mutation:** 13 mutants of the backend's linkage and the harness, all caught.

