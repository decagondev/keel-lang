---
title: "KEEL-113: Port the resolver"
section: tickets
summary: "Name resolution in Keel, diffed against the C++ resolver with a resolution dump."
---

# KEEL-113: Port the resolver

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.2 Self-host the front end |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-112](KEEL-112-port-parser-to-keel.md), [KEEL-128](../E08-stdlib/KEEL-128-hash-and-ord-for-str.md), [KEEL-132](../E08-stdlib/KEEL-132-map-with-owned-values.md) |
| Status | Done |

## Summary

`keelc resolve` resolves every name of a program as `keel check` does: the root file, the prelude (std.core, std.option, std.result) and each std module it uses, read from a std directory. A new C++ tool, `namedump`, prints the C++ resolver's output in the same form: every definition, every name use with the definition it resolves to, and the resolver's diagnostics. The two are diffed byte for byte over the corpus and over mutated files, as the lexer and parser were.

Split from the original KEEL-113 (resolver, types and ownership) on 2026-12-01, by the project lead's decision: types are [KEEL-136](KEEL-136-port-type-checker.md), ownership [KEEL-137](KEEL-137-port-ownership-checks.md). What is proven of keelc stays safety and termination; agreement with C++ comes from the diff.

## Manual first

Internal component with no user-facing manual page. Update docs/architecture/13-bootstrap.md instead.

## Subtasks

- [x] namedump: the C++ resolver's definitions, uses and diagnostics, for a file and a std directory
- [x] keelc's tree keeps what resolution needs as hidden nodes: names with their spans, paths by segment, type and const parameters, bounds (the parse diff unchanged)
- [x] `keelc resolve --std DIR FILE...`: module loading, declaration, imports, cycles, scopes, patterns, suggestions, N0001 to N0007 and W0003
- [x] lexdiff.py `--stage resolve`, a selfhost diff test with mutations, and the benchmark
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- `keelc resolve` and namedump print the same for every corpus file and for mutated files
- Every keelc function proves (safety and termination)
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done 2026-12-01.

**The port.** `keelc/src/resolve.kl` holds the resolver in about 2,300 lines (docs/architecture/13-bootstrap.md section 9). `keelc resolve [--quiet] --std DIR FILE…` loads each file's program as `keel check` does and prints what namedump prints. keelc proves 2,533 obligations, termination included, and trusts none of its lines.

**The tree.** A node's `name` and `segs` give the resolver every name and path with their tokens; generics, bounds and a `use`'s braced names are hidden nodes. The parse diff is unchanged.

**The differential.** `selfhost/resolve-diff.ktest` gives identical output on 2,316 programs, 43 fixed inputs (five of them over a std directory of their own) and 2,000 seeded edits (SELF-006). 18,000 more edits were clean during the port; the two differences they found are fixed and are fixed inputs now. `selfhost/lex-diff-control.ktest` checks that the comparison isn't vacuous at this stage too.

**Speed.** keelc resolve runs at 0.83x the time of the C++ front end and resolver on the same 2,324 programs, gated at 2x (SELF-007).

**Bugs.** BUG-0079 (S1, fixed): the C++ resolver read its definition table out of range for a type or pattern path through another module's name defined twice (`shapes.D.A`).

**Mutations.** 14 of 15 caught; R11 (uses sorted by target as numbers) is equivalent, since no two uses share a span.
