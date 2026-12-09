---
title: "KEEL-053: C backend: functions, integers, control flow"
section: tickets
summary: "Emit C11 for W1 subset with #line directives and name mangling."
---

# KEEL-053: C backend: functions, integers, control flow

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.5 Run it |
| Story | US-05.2: as a Keel programmer, I want readable generated C with #line mapping, so that I can debug with gdb/lldb |
| Depends on | [KEEL-052](KEEL-052-ghost-eraser.md) |
| Status | Done |

## Summary

Emit C11 for W1 subset with #line directives and name mangling.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] C AST + printer
- [x] Type mapping for ints/bool
- [x] Functions, let/var, if, return, calls
- [x] Name mangling (`@export` moved to W5: see Outcome)
- [x] #line mapping
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Generated C compiles warning-free with -Wall -Wextra on gcc and clang
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Test: differential run of W1 examples

## Outcome

- **C emission:** `keel::cgen::emit_c` (compiler/cgen) writes C11 directly from the erased HIR. A separate C AST added nothing for W1's subset, so there is a small printer and no tree. Calls become statements into temporaries, which keeps Keel's left-to-right order.
- **Type mapping:** fixed-width integers map to `<stdint.h>` types, `bool` to `bool`, `()` to `void`, and `str` to the shim's `keel_str`.
- **Operators:** proven operators are plain C. Wrapping operators and shifts go through `uint64_t`, so no signed overflow reaches C. Literals keep their type, including the most negative value.
- **Name mangling:** `keel_<module>_<fn>`, locals suffixed by their id, and any Keel name made a valid C identifier (`c_identifier`).
- **Deviation:** `@export` moved to KEEL-081/KEEL-083 (W5). Item attributes do not parse until KEEL-083. The mangling has one entry point for the override.
- **#line mapping:** every statement carries `#line <n> "<file>"`.
- **Acceptance:**
  - Generated C compiles with `-Wall -Wextra -Werror -pedantic` on gcc and clang, at -O1 and -O2.
  - `tests/run/` runs each program through every configuration and requires identical output: the differential test.
- **Laws:**
  - CG-001 raised to Tested: the run matrix's ASan+UBSan build
  - CG-002 added: identical output across configurations
  - mutations G1 to G12, all caught
