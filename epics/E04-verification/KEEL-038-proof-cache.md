---
title: "KEEL-038: Proof cache"
section: tickets
summary: "Content-addressed cache of Valid verdicts in .keel/cache/proofs."
---

# KEEL-038: Proof cache

| Field | Value |
|---|---|
| Epic | [E04 Verification Engine](README.md) |
| Wave | W2 Loops and Arrays |
| Slice | S2.3 Fast, explainable proofs |
| Story | US-04.4: as an AI agent, I want fast, cached, deterministic proof results in JSON, so that I can iterate in a tight loop |
| Depends on | [KEEL-035](KEEL-035-proof-engine-parallel-scheduling-timeouts-determ.md) |
| Status | Done |

## Summary

Content-addressed cache of Valid verdicts in .keel/cache/proofs.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-prove(1)](../../manual/keel-prove.1.md)

## Subtasks

- [x] IProofCache, DiskCache, MemoryCache
- [x] Hash of normalized SMT-LIB + solver id/version/options
- [x] Only Valid cached
- [x] `keel prove --no-cache`, cache stats in --timings (the count is in the report; `--timings` prints it in KEEL-039)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Warm re-run of examples < 200 ms
- Editing one body re-proves only that function
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: cache transparency (warm == cold verdicts)

## Outcome

- **Manual first:** keel-prove(1) gets a proof-cache paragraph (where, the key, only proofs, safe to delete or share, `--no-cache`), and `--no-cache` is no longer marked W2. keel(1): `-C` must exist.
- **IProofCache, DiskCache, MemoryCache:** in keel_proof, safe for concurrent workers. A disk entry is an empty file at `<dir>/<key[0..2]>/<key>`. An unwritable directory is no cache, never an error.
- **Hash of normalized SMT-LIB + solver id/version/options:**
  - the SHA-256 of a format tag, `keel <version>, z3 <version>` and the normalized query's SMT-LIB
  - `keel::sha256_hex` is in support, tested against the NIST vectors (HASH-001)
  - keel's version is in the key so that a cache bug in one release cannot poison the next
  - the timeout is deliberately not in it
- **Only Valid cached:** failures, timeouts and unsupported constructs are re-tried on every run. PROOF-001 is tested by `tests/proofs/cache-{must_pass,must_fail,inputs}.ktest` (cold, warm and uncached print the same, and a warm run adds nothing) and by unit tests.
- **`keel prove --no-cache`, cache stats in --timings:** `--no-cache` works. `Report::cached` counts hits, and `--timings` (KEEL-039) prints it.
- **Acceptance:**
  - **Warm re-run of examples < 200 ms:** 16 to 25 ms. A warm run makes no solver: `driver/keel prove: a warm cache needs no solver, and editing one body re-proves only it` asserts zero solvers, which makes the speed deterministic to test.
  - **Editing one body re-proves only that function:** the same test counts the checks after editing `g` and requires exactly `g`'s own.
- **Found and fixed:**
  - BUG-0027, a missing `-C` directory was accepted
  - test isolation: each driver test and law process now runs in a fresh directory
- **Mutations:** K1 to K9, all caught.
