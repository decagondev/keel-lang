---
title: "KEEL-139: Fast proofs of functions on large structs"
section: tickets
summary: "keel prove spends its time building and normalizing queries, not solving: keelc's build takes 13 minutes with every proof cached."
---

# KEEL-139: Fast proofs of functions on large structs

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.3 Self-host the back end |
| Story | US-04.4: as an AI agent, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop |
| Depends on | [KEEL-136](../E10-self-hosting/KEEL-136-port-type-checker.md) |
| Status | Todo |

## Summary

At KEEL-136, `keel build` of keelc/ takes 14 to 17 minutes on two cores, and 13 with all 4,573 obligations already in the proof cache (`--timings`: 0 ms of solving). The time goes to keel's own work on each obligation before the cache lookup:

- `FunctionVc::relevant` walks every fact and the path for the functions they apply;
- the normalizer (`logic.cpp` `Normalizer::key` and `order`) and `to_smtlib` key the query.

The queries are large because the checker's `&mut self` is a struct of about 100 fields, and each version of it brings a fact about every field (`(and (<= 0 (%check.Checker.cur v133)) ...`). Walking each shared subterm once in `relevant` did not change the time measurably. Found by the project lead's review of KEEL-136 (2026-12-03). It matters before KEEL-114 and KEEL-115 at least double keelc.

## Manual first

keel-prove(1) PROOF CACHE: say what a cached run still costs, if that changes.

## Subtasks

- [ ] Profile a cached `keel prove` of keelc/ and split the time among VC generation, relevance, normalization and printing
- [ ] Keep the per-field facts of a struct version out of queries that do not read those fields, or state them once per version
- [ ] Key the cache without printing and normalizing the whole query where a cheaper key is as sound
- [ ] A bench of a cached `keel prove` of keelc/, gated, with the time at the start and the end

## Acceptance criteria

- A cached `keel prove` of keelc/ takes at most a fifth of its KEEL-136 time, on the same machine
- No obligation's verdict changes, over the proof corpus and keelc/
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- The cache key stays a function of the query's meaning: the existing cache and determinism tests (PROOF-002), unchanged
