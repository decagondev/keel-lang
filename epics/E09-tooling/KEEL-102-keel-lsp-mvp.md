---
title: "KEEL-102: keel lsp MVP"
section: tickets
summary: "Diagnostics, hover with contracts, go-to-definition, proof status code lens, formatting."
---

# KEEL-102: keel lsp MVP

| Field | Value |
|---|---|
| Epic | [E09 Developer Tooling](README.md) |
| Wave | W6 Tooling and Std |
| Slice | S6.1 Editor experience |
| Story | US-09.2: as a Keel programmer, I want live proof status in my editor, so that I see what's proven as I type |
| Depends on | [KEEL-100](KEEL-100-keel-fmt.md), [KEEL-038](../E04-verification/KEEL-038-proof-cache.md) |
| Status | Done |

## Summary

Diagnostics, hover with contracts, go-to-definition, proof status code lens, formatting.

## Manual first

Write or update these man pages and get them reviewed **before** writing code (ADR-0009):

- [keel-lsp(1)](../../manual/keel-lsp.1.md)

## Subtasks

- [x] Manual first
- [x] JSON-RPC over stdio
- [x] Incremental front end per file
- [x] Background proving with cancellation
- [x] VS Code extension sample config
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Proof status updates within 1 s of an edit on examples
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-11-25. **Proof status updates within 1 s of an edit on every example:** `regress/lsp/timing.ktest` edits each example twice, after proving it, and checks that each status comes in time (10 s in sanitized builds).

- **Decided with the project lead:** the ticket's five features plus rename; proving after each edit, after a pause, cancelled by the next; the package's disk cache, shared with keel prove; a minimal VS Code extension directory.
- **JSON-RPC over stdio:** a JSON reader and writer of its own (LSP-001), Content-Length framing, the initialize, shutdown and exit lifecycle, and the protocol's error codes. Positions are UTF-16, or UTF-8 when the client offers it (LSP-002).
- **The front end per change:** every change compiles the file's project (its package, or the file alone) with the editor's texts, through ownership. That is fast enough on every example, so nothing incremental within a file was needed. It feeds diagnostics, hover, definition, lenses and rename. The driver gained `find_project`, `load_project` and `cache_solver_id`.
- **Background proving with cancellation:** one worker thread, 150 ms after the last change, on a snapshot of the texts. `proof::Options::cancel` stops a run before its next obligation, and a result is used only for the newest text. Each function's status is a code lens and a `keel/proofStatus` notification.
- **Rename** is checked by compiling the renamed project: a new error, or a name bound elsewhere, refuses it (LSP-003, on every definition of the examples). A struct pattern's field names are not indexed yet, so renaming such a field is refused.
- **VS Code:** `tools/editors/vscode` (package.json, extension.js, language-configuration.json, README), checked by `vscode_extension_matches_manual`.
- **Tests:** a scripted client (`tests/regress/lsp/client.py`) and 13 ktests (lifecycle, exit, diagnostics, proving, cancellation, an edit during a slow proof, hover and definition, rename, formatting, positions, packages, timing, the rename law), unit tests for JSON, framing, positions, URIs, projects and proof cancellation, and two property laws.
- **Mutation testing:** 35 mutants, all caught. Two needed new tests: a framing test and `stale.ktest`, an edit during a slow proof.
- **Not done here:** syntax colouring for VS Code, renaming fields named in struct patterns, go to definition into std's sources, and incremental compilation within a file (not needed at the examples' size).

