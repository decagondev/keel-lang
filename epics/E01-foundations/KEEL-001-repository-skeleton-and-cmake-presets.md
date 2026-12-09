---
title: "KEEL-001: Repository skeleton and CMake presets"
section: tickets
summary: "Create the C++20 CMake superbuild with one target per compiler library, presets for dev/release/asan, and the directory layout from the architecture o"
---

# KEEL-001: Repository skeleton and CMake presets

| Field | Value |
|---|---|
| Epic | [E01 Foundations and Process](README.md) |
| Wave | W0 Foundations |
| Slice | S0.1 Buildable skeleton |
| Story | US-01.1: as a language contributor, I want to clone and build with one command, so that I can start contributing in minutes |
| Depends on | none |
| Status | **Done** (2026-11-17) |

## Summary

Create the C++20 CMake superbuild with one target per compiler library, presets for dev/release/asan, and the directory layout from the architecture overview.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Top-level CMakeLists with `compiler/<lib>` subdirectories as static libraries
- [x] CMakePresets.json: dev, release, asan-ubsan, coverage
- [x] Pin Z3 version via find_package + version check
- [x] `.clang-format`, `.clang-tidy`, `.editorconfig`
- [x] Enforce dependency rules with target_link_libraries PRIVATE visibility
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Outcome

- **Acceptance verified:** `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` passes on GCC 13.3 and Clang 18.1. The `release`, `asan-ubsan` and `coverage` presets also pass all 6 smoke tests.
- **Upward include fails:** checked by `layer_upward_include_fails`, which asserts the failure *reason*, and confirmed by 4 mutations (see DEVLOG 2026-11-17).
- **Decisions:** ADR-0012 (Z3 version policy). Architecture diagram gained `proof --> diag`.
- **Bugs found and fixed:** BUG-0001, BUG-0002.

## Acceptance criteria

- `cmake --preset dev && cmake --build --preset dev` succeeds on gcc ≥ 11 and clang ≥ 14
- A deliberate upward include (e.g. lex including proof) fails to build
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Smoke: configure+build in CI
