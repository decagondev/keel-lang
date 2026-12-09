---
title: "KEEL-006: Unit and property test setup"
section: tickets
summary: "doctest for unit tests, RapidCheck for laws. Establish the `LAW(...)` macro convention so every property links to a law ID in the Assurance Ledger."
---

# KEEL-006: Unit and property test setup

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.3 Test harness |
| Story | US-01.3: as a contributor, I want laws for each component expressed as executable properties from day one, so that the move to proofs is mechanical later |
| Depends on | [KEEL-003](KEEL-003-support-arena-interner-span-sourcemap-result.md) (harness pulled forward into it) |
| Status | **Done** (2026-11-17) |

## Scope change (2026-11-17)

KEEL-003's acceptance criterion ("all support laws pass as RapidCheck properties") needs the test harness, but this ticket depended on KEEL-003, which made a cycle. **The minimal harness moved into KEEL-003:** fetching doctest and RapidCheck, the `LAW(...)` macro, and ctest registration with `unit` and `prop` labels. This ticket keeps the rest: the ledger uniqueness check, the conventions doc, and any harness polish. See DEVLOG 2026-11-17.

## Summary

doctest for unit tests, RapidCheck for laws. Establish the `LAW(...)` macro convention so every property links to a law ID in the Assurance Ledger.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Vendor doctest single header (done in KEEL-003: FetchContent, pinned commit)
- [x] Fetch RapidCheck via FetchContent (done in KEEL-003)
- [x] `LAW("LEX-001", ...)` helper macro (done in KEEL-003)
- [x] First laws for support/ (done in KEEL-003)
- [x] Ledger rows for each law
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **`ctest -L prop` runs all laws:** 13 laws, 10k cases each.
- **Each law appears in the ledger, enforced by the build.** `ledger_is_consistent` runs on every build. It goes beyond "IDs are unique": every `LAW` has a row at `Property` or higher, no `Property` row lacks a `LAW`, every test named in *Enforced by* exists in ctest, and `Stated` matches `—` (LEDGER-001 to LEDGER-006).
- **Conventions doc:** Testing Strategy §2.1 (row format and the six laws) and `tests/README.md` ("Keeping the ledger honest").
- **Checker tests:** 10 ktest fixtures, one valid and one per way a ledger can be wrong. 7 mutations of the checker were all caught. L7 survived at first and led to a new fixture.
- **Found on the first real run:** the DIAG-007 row named two tests that do not exist (BUG-0011), and `%{python}` was empty in every ktest file (BUG-0010).
- **Totals:** 99 tests pass on GCC dev and release, Clang dev, and Clang ASan/UBSan.

## Acceptance criteria

- `ctest -L prop` runs all laws
- Each law appears in living/ASSURANCE_LEDGER.md
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Meta: ledger IDs unique (script check)
