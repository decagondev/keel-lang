---
title: Engineering Standards
section: design
summary: C++ conventions, module rules, code review, branching and CI for the Keel compiler.
---

# Engineering Standards

## 1. C++ rules

| Rule | Why |
|---|---|
| C++20. `-Wall -Wextra -Wpedantic -Wswitch-enum -Werror` in every preset | Catch mistakes early, and missing `switch` cases in particular |
| `-fno-exceptions -fno-rtti` in compiler libraries | ADR-0010 |
| No raw `new`/`delete`. Arenas for IR, `std::unique_ptr` for the rest | No leaks or double frees |
| No global mutable state | Testability. Everything goes through `CompilerContext` |
| `enum class` + `switch` for node kinds, never `dynamic_cast` | Exhaustiveness |
| Functions ≤ 60 lines. Files ≤ 800 lines | Readability (P3) |
| One public header per library: `compiler/<lib>/include/keel/<lib>.h` | Narrow interfaces (I in SOLID) |
| Interfaces are pure abstract classes named `I*`, or small concepts | Dependency inversion |
| `std::string_view` / `std::span` for non-owning parameters | Clear ownership |
| `[[nodiscard]]` on every `Result`-returning function | Errors cannot be ignored |
| Assertions: `KEEL_ASSERT(cond, "msg")` is active in debug and fuzz builds | Internal invariants |

## 2. Naming

- Types `PascalCase`, functions and variables `snake_case`, constants `kCamelCase`, macros `KEEL_UPPER`.
- Files are `snake_case.cpp` / `.h`. One main class per file.
- Diagnostic codes are referenced by named constants: `diag::V0003_Overflow`.

## 3. Module layout

```text
compiler/<lib>/
  include/keel/<lib>.h      # the ONLY header other libs may include
  src/<lib>.cpp, src/*.h    # private; <lib>.cpp includes its own header first
  CMakeLists.txt            # one keel_add_library(...) call
tests/unit/<lib>/           # doctest
tests/prop/<lib>/           # RapidCheck laws
```

Tests for a library are one call each, in `tests/unit/CMakeLists.txt` and `tests/prop/CMakeLists.txt`: `keel_add_tests(<lib> unit|prop SOURCES ...)`. The test executable links only that library, so tests obey the layering too.

A library's whole build definition is one call:

```cmake
keel_add_library(parse
    SOURCES      src/parse.cpp
    PUBLIC_DEPS  ast          # its public header includes keel/ast.h
    PRIVATE_DEPS lex diag support)
```

Adding a dependency edge between libraries requires updating both the diagram in [Architecture Overview](architecture/00-overview.md) §3 and `cmake/KeelLayers.cmake` in the same PR. Configure fails if they disagree with the code.

## 3a. Building

**Prerequisites:** CMake ≥ 3.25, Ninja, GCC ≥ 11 or Clang ≥ 14, and Z3 ≥ 4.13. CI pins Z3 4.13.x (ADR-0012). The `asan-ubsan` preset also needs Clang's sanitizer runtime: `libclang-rt-<ver>-dev` on Debian/Ubuntu (bundled with Xcode and Homebrew LLVM).

| Platform | Z3 install |
|---|---|
| macOS | `brew install z3` |
| Any (incl. Ubuntu 24.04, whose apt Z3 is too old) | `pip install z3-solver==4.13.4.0`, then pass `-DZ3_ROOT=$(python3 -c "import z3,os;print(os.path.dirname(z3.__file__))")` |
| From source | Z3's own CMake install. Found automatically via `Z3Config.cmake` |

| Preset | Use |
|---|---|
| `dev` | Debug, assertions on. Day-to-day work |
| `release` | Optimized, assertions off |
| `asan-ubsan` | Clang with AddressSanitizer and UndefinedBehaviorSanitizer |
| `coverage` | GCC with `--coverage` |

```sh
cmake --preset dev            # add -DZ3_ROOT=... if Z3 is not in a standard location
cmake --build --preset dev
ctest --preset dev
```

The first configure fetches **doctest** and **RapidCheck** at pinned commits (`cmake/KeelTesting.cmake`), which needs network access. Offline, point CMake at local checkouts with `-DFETCHCONTENT_SOURCE_DIR_DOCTEST=<dir> -DFETCHCONTENT_SOURCE_DIR_RAPIDCHECK=<dir>`.

Machine-specific settings (such as `Z3_ROOT`) belong in a git-ignored `CMakeUserPresets.json`, never in `CMakePresets.json`.

Warnings are errors in every preset. A new warning is fixed, not suppressed, unless a comment explains why.

## 4. Keel code style (std, examples, later the compiler)

Defined in `keel-style(7)` and enforced by `keel fmt`. In short: contracts first, short functions, expression bodies (`= expr`) for one-liners, no comments that repeat the contract.

## 5. Git and review

- Trunk-based: short-lived branches named `KEEL-123-short-name`, squash-merged.
- Commit title: `KEEL-123: imperative summary`.
- One approving review. **Two** for TCB directories (`vc/`, `logic/`, `smt/`, `cgen/`, `rt/`, `std/**/trusted`), recorded in CODEOWNERS.
- PRs stay under ~400 changed lines (excluding generated files and tests). Larger work is split into slices.
- **`main` is protected.** The single required status check is `ci-ok` (see [Testing Strategy §6](04-testing-strategy.md#6-ci-lanes)). Code-owner review and up-to-date branches are required, and force pushes are blocked. Apply the protection once per repository with `tools/ci/protect-main.sh <owner/repo>`. It is idempotent, so re-running it after a policy change is safe.

## 6. Releases

- One tag per wave exit: `v0.<wave>.0`. Patch tags for fixes.
- CHANGELOG is updated from the living doc. Site is republished.
- No stability promises before `v1.0` (after W7). Breaking changes are listed in the CHANGELOG with a migration line.
