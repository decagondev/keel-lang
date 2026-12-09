---
title: "KEEL-003: support/: Arena, Interner, Span, SourceMap, Result"
section: tickets
summary: "Foundation types as specified in architecture/01."
---

# KEEL-003: support/: Arena, Interner, Span, SourceMap, Result

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.2 Foundation libraries |
| Story | US-01.3: as a contributor, I want laws for each component expressed as executable properties from day one, so that the move to proofs is mechanical later |
| Depends on | [KEEL-001](KEEL-001-repository-skeleton-and-cmake-presets.md) |
| Status | **Done** (2026-11-17) |

## Summary

Foundation types as specified in architecture/01.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Arena bump allocator with alignment
- [x] Interner (Symbol <-> string_view)
- [x] Span, FileId, SourceMap with lazy line tables
- [x] Result<T,E> (~60 lines)
- [x] Typed ID template `Id<Tag>`
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **10k-case laws:** SUP-001 to SUP-009 run as RapidCheck properties with `max_success=10000`, confirmed in the test log. SUP-010 is checked on object code for every compiler library.
- **No exceptions or RTTI:** compiler flags (ADR-0010) plus a symbol-table check on each `libkeel_*.a`. A mutation that drops the flags and adds a polymorphic class is caught.
- **Test totals:** 61 tests (29 smoke, 23 unit, 9 laws) pass on GCC dev, GCC release, Clang dev, Clang ASan/UBSan and GCC coverage. clang-format and clang-tidy are clean.
- **Mutation testing:** 11 planted bugs (9 implementation, 2 guardrail), all caught. One (M5) survived at first and led to a stronger SUP-001.
- **Scope change:** the minimal test harness (doctest, RapidCheck, `LAW`, ctest labels) moved here from KEEL-006 to break a dependency cycle.
- **Bugs:** BUG-0004 (GCC `-Wnull-dereference` false positive breaks release builds) and BUG-0005 (the interner ownership law was vacuous).

## Acceptance criteria

- All support laws pass as RapidCheck properties with 10k cases
- No exceptions/RTTI in the library
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Law: str(intern(s)) == s
- Law: line_col/offset round-trip
- Law: interning is injective
