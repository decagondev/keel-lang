---
title: "KEEL-051: Pass pipeline and error barrier"
section: tickets
summary: "Pass interface, Pipeline, CompilerContext, stop-after per command, --time-passes."
---

# KEEL-051: Pass pipeline and error barrier

| Field | Value |
|---|---|
| Epic | [E05 Code Generation, Driver and Runtime](README.md) |
| Wave | W1 Hello, Proof |
| Slice | S1.1 Parse a function |
| Story | US-05.3: as a CI engineer, I want stable exit codes and a project file, so that builds are scriptable |
| Depends on | [KEEL-050](KEEL-050-keel-binary-version-help-subcommand-dispatch.md), [KEEL-004](../E01-foundations/KEEL-004-diag-diagnostic-diagsink-human-and-json-renderer.md) |
| Status | Done |

## Summary

Pass interface, Pipeline, CompilerContext, stop-after per command, --time-passes.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Pass interface
- [x] Pipeline runner with error barrier
- [x] CompilerContext
- [x] Composition root in driver/main.cpp
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `keel check` runs lex→parse through the pipeline
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

- **Pass interface:** `Pass` with a name, a `Stage`, `needs_clean_input()` (the barrier) and `run(CompilerContext&)` returning `Ok` or `InternalError`.
- **Pipeline runner with error barrier:**
  - runs passes in stage order up to `--stop-after`
  - stops before a pass that needs a clean program once there are errors, and on an internal error
  - records each pass's time (`--time-passes`)
- **CompilerContext:** sources, names, diagnostics and arena, then tokens, module, resolution, typing and HIR as each pass leaves them, plus internal errors and timings.
- **Composition root in driver/main.cpp:** `main` installs the internal-error handler and builds the `Toolchain` (`check_pipeline` today; solver, cache and back end later). Tests build their own toolchains with fake passes.
- **Acceptance:** `keel check` runs lex, parse, resolve, types and lower through the pipeline (`front_end_pipeline()`).
- **Internal errors exit 3** (keel(1) EXIT STATUS), with no diagnostics. This includes a failed `KEEL_ASSERT`, through support's new `set_assertion_handler`, tested in a forked child.
- **Tests:** `tests/unit/driver/pipeline_test.cpp`: order, stop-after, the barrier, internal errors, timings, the toolchain seam, a sabotaged typing, a pass without its input, and the assertion handler.
- **Mutations:** 11, all caught. **Laws:** none changed; DRV-001 still holds (exit 3 is not reachable from a command line).
