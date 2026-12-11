---
title: Devlog
section: living
summary: The running story of Keel's design and development. Newest first.
---

# Devlog

Newest entries first. The format is described in [Living Documents](../docs/05-living-documents.md#devlog-entry-format). **Every PR touching compiler/, std/, manual/ or docs/ adds an entry.**

## 2026-12-11: KEEL-137 borrows in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-137-borrows

**What:**
- **The third part of KEEL-137** (docs/architecture/13-bootstrap.md section 12): borrows.cpp in Keel, `keelc/src/borrows.kl`, function for function. It covers loans, the locals that carry them, liveness, conflicts (O0002 to O0004) and the second-class rules (O0005, O0006). About 1,000 lines, all proven, nothing trusted. The aliasing validator is the next part.
- **Sets as bitsets:** borrows.cpp's ordered sets of loans, parameters and live locals are bitsets read in ascending order, so the first conflicting loan is the same one.
- **Payload spans in keelc's checker:** O0005 points at a payload's type as written, which keelc did not keep.
- **Diagnostics sorted as `keel check` shows them.** borrows.cpp reports the declarations' O0005 in an `unordered_map`'s order. owndump now prints `CollectingSink::sorted()`, and `keelc own` sorts its move and borrow diagnostics the same way, each once.
- **The differential** (`selfhost/own-diff.ktest`): 0 differences on 2,353 programs, 84 fixed inputs (3 new for borrows) and 2,000 seeded edits.
- **Mutations:** B1 (shared conflicts with shared), B2 (a reborrow drops the outer loan), B4 (a write into part of a local does not read it), B5 (any local reference counts as from the first parameter) and B6 (a `str` is not second-class) are caught. B3 (the result not live at `return`) survives, and is equivalent: lowering writes `_0` last, and only `dead` statements and the jump to the return block follow it, so no access can meet its loans.
- **BUG-0085 found:** two private structs named `Reported`, in moves.kl and borrows.kl, gave two `Vec` instances one C name, and keelc did not build (C0001). borrows.kl's is `Conflict`; the cgen fix is its own PR.
- **lexdiff skips `.claude/`:** another session's worktree there doubled the corpus with another branch's files.

**Learned:**
- **A dump should show what users see.** The move check reports in program order, and that was fine. The borrow check's declarations come out of a hash table, so the raw report order depends on the standard library. `keel check` sorts before rendering, so the dump should sort too, and the port then has no reason to copy a hash table's order.
- **A name unique in its module is not unique in the C.** Instances of generic functions are named after their arguments' bare names, so the first module to reuse a private type's name broke the build. Only building the whole program found it.

## 2026-12-10: KEEL-137 moves in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-137-moves

**What:**
- **The second part of KEEL-137** (docs/architecture/13-bootstrap.md section 12): moves.cpp in Keel, `keelc/src/moves.kl`, function for function. It reports O0001 and O0007 with the same messages, labels, notes and help as the C++. About 900 lines, all proven, nothing trusted.
- **Spans first.** The move check's diagnostics point into the source, and no earlier dump printed a span, so keelc's HIR had none. Every HIR node now carries the span lower.cpp gives it, and the KIR passes them on as own.cpp does.
- **`keelc own --std DIR FILE`** prints every KIR statement's, operand's and terminator's span, then the move diagnostics. `tests/tools/owndump.cpp` prints the same from compiler/own. lexdiff's new `own` stage compares them, and the bench and stage loops in lane.sh know it.
- **The differential** (`selfhost/own-diff.ktest`): 0 differences on 2,352 programs, 81 fixed inputs (2 new for moves: a value moved on a loop's earlier iteration, two fields moved out of order, a part written after its owner moved, a payload moved, an error in a generic's instance) and 2,000 seeded edits. 24 repository programs report 102 move errors between them. `selfhost/own-diff-control.ktest` shows the stage is not vacuous.
- **lexdiff compares in parallel:** each program runs on both sides in a pool of threads, one per core, and the results are read in order, so the output is what a serial run prints. Serially, `selfhost/hir-diff` took 577 s of its 600 s limit, and `kir-diff` and `own-diff` ran past it. In parallel hir-diff takes 101 s, kir-diff 77 s and own-diff 68 s.
- **Mutations:** M1 (a `&mut` argument moved, not lent again), M2 (nothing put back after a move out of `*r`), M4 (a write that clears only the place's owners, not its parts) and M5 (the last overlapping path reported, not the first in the map's order: only the new fixed input catches it) are caught by the diff. M3 (a scope's start and end keep its moves) survives, and is equivalent: a Keel `let` or `var` always has a value, so every `live` is followed by a write of the whole local, which clears its moves anyway.

**Learned:**
- **A map's order is behaviour.** When several moved paths overlap a use, moves.cpp names the first in its `std::map`, not the first moved. The port keeps a vector and has to pick the least by the same ordering. A fixed input moves two fields in the other order so that a port that reports the first one moved fails the diff.
- **A limit nobody watches gets crept up on.** Each stage's diff adds a little to the last, and hir-diff had reached 96% of the limit before anything failed. A test that runs one program at a time on a 16-core machine was the cause; raising the limit would have hidden it.
- **Under `&mut self`, a length checked before a push is not a length after it.** Eleven vector accesses that looked guarded did not prove: after a push to another field of `self`, the prover no longer knew the bound. Each access now guards itself.

## 2026-12-10: KEEL-137 the KIR in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-137-kir

**What:**
- **KEEL-137 in four parts** (docs/architecture/13-bootstrap.md section 12): the KIR, moves, borrows with the aliasing check, then drops. Each part is diffed against the C++ before the next. This is the first part.
- **keelc's KIR** (`keelc/src/kir.kl`): own.cpp's lowering of each exec function to a control-flow graph, function for function, and its dump. `keelc kir --std DIR FILE` prints what `keel check --dump-kir` prints. About 1,500 lines, all proven, nothing trusted.
- **The HIR grew three things the KIR reads:** each asm operand's direction, and, through `Lowerer`, a function's module and an instance's type arguments for its title. The HIR dump never printed them.
- **The differential** (`selfhost/kir-diff.ktest`): 0 differences on 2,350 programs, 74 fixed inputs (3 new for the KIR: every rvalue and terminator, compound assignment through projections, loops and scopes, patterns and guards, asm in, out and inout) and 2,000 seeded edits. The first full diff found nothing.
- **lexdiff's `kir` stage** cuts the reference at its first diagnostic, as the `hir` stage does. A control test of its own (`selfhost/kir-diff-control.ktest`) shows the stage is not vacuous. The bench lane now gates `keelc kir` at 2x, but it has not run yet: it needs a release build.
- **Mutations:** K1 to K5, all caught by the diff: an inout operand not read, scopes ended in the order written, a block's value left in its local, unreachable blocks kept, and `||` branching like `&&`.

**Learned:**
- **The prover catches some mutants before the diff can.** Two first-draft mutants (scopes ended in order, pruning skipped) no longer proved, an overflow and an unguarded index, so they never reached the diff. A mutant has to build to test the diff, so each was rewritten in a provable form.
- **A dump decides what a port must carry.** The HIR dump never printed a function's module or an instance's arguments, so keelc's HIR never kept them, and the KIR's titles needed both.

## 2026-12-10: site/ is build output, not committed
**Wave/slice:** none (repository hygiene) · **Author:** Tom Tarpey · **PR:** untrack-site

**What:**
- **`site/` untracked:** its 271 generated pages leave the index and `/site/` joins `.gitignore`. They were last committed with the import, so by the next day 44 pages differed from a fresh build and ADR-0014's page was missing. Nothing read them: `pages.yml` builds its own copy on every merge to `main` and publishes that.
- **Docs:** README.md and tools/site/README.md say where the site comes from; CLAUDE.md says it is ignored.
- **lane.sh:** the site lane's comment named ci.yml's site job, which moved to full.yml in ADR-0014.

**Learned:**
- **Generated files in git need an owner or a gate.** Nothing rebuilt `site/` on a doc change and nothing compared it with a fresh build, so it drifted on the first day of new docs. Build output that a workflow already regenerates has no reason to be committed.

## 2026-12-10: heavy CI lanes run on demand
**Wave/slice:** none (CI) · **Author:** Tom Tarpey · **PR:** ci-on-demand

**What:**
- **ADR-0014:** pushes and PRs run only `format` and `living`, gated by `ci-ok` as before. The build-and-test matrix, `proofs` and `site` move to `.github/workflows/full.yml`, which runs only when started by hand (`workflow_dispatch`).
- **Why:** every CI run since the import was cancelled at the 10-minute job limit. The keelc self-host build alone takes 13 to 17 minutes, and even the release build behind `proofs` and `site` overran on a cold runner. The full suite already runs locally, in WSL, before every push.
- **Time limits that fit:** 180 minutes for build-and-test (the sanitizer leg proves keelc for over an hour), and 30 for `proofs` and `site`.
- **macOS dropped:** nobody runs it, and GitHub no longer accepts the `macos-14` runner configuration. Q-10's newest-Z3 canary went with it, so Q-10 is reopened.
- **No guardrail changes:** `ci-ok` still needs every job in `ci.yml` and blocks failed, cancelled and skipped ones (CI-001, CI-006). CI-003 already gives a workflow that only a person can start up to 360 minutes, and holds it to 10 if a push or PR trigger is ever added.
- **Docs:** Testing Strategy §6.1, tools/ci/README.md and CLAUDE.md describe the split.

**Learned:**
- **A time limit that always fires checks nothing.** Every run ended "cancelled", so a red `ci-ok` said nothing about the code, and PRs merged on top of it anyway. A gate is only worth having when it can go green.

## 2026-12-09: LF line endings on every checkout
**Wave/slice:** none (repository hygiene) · **Author:** Tom Tarpey · **PR:** lf-line-endings

**What:**
- **`.gitattributes`:** `* text=auto eol=lf`, so every text file checks out with LF whatever the machine's `core.autocrlf`. Fuzz corpora and crash regressions are `-text`, so their bytes are never normalized.
- **Why:** a clone made with Git for Windows (system `core.autocrlf=true`) and built in WSL failed 191 of 1,004 tests. Golden files compared byte for byte against LF output, `sh` read `set -eu\r` as an illegal option, and the unit tests that read the manual and keyword tables did not match. The compiler itself was fine: `selfhost/build-keelc` passed in the same run.
- **No content changes:** every text file in the index was already LF (`git ls-files --eol`), so no stored file changes. An existing CRLF clone needs one fresh checkout (`git rm --cached -r -q .` then `git reset --hard`, on a clean tree); `git add --renormalize` is the wrong tool there, since it would stage the CRLF working copies of the `-text` fuzz files as they are.

**Learned:**
- **The checkout is part of the test environment.** Byte-for-byte goldens and `/bin/sh` scripts assume LF; a repository that never said so relied on each machine's git config, and the first Windows clone broke 191 tests without a line of code changing.

## 2026-12-05: KEEL-138 lowering to HIR in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-138

**What:**
- **keelc's lowering** (docs/architecture/13-bootstrap.md section 11): compiler/types/src/lower.cpp and the HIR, in Keel. `keelc hir --std DIR FILE` loads, resolves, checks and lowers a program, and prints the HIR in `hir::dump`'s format.
  - About 3,000 lines: hir.kl (the HIR in pools, and its dump) and lower.kl (one `Lowerer`, function for function with lower.cpp). Everything is proven and nothing is trusted.
  - The checker now records what lowering needs by node slot: each `seq`/`set`/`map` operation, each trait operator, each `size_of`/`align_of` type, each pointer `+`, and the exported functions. Its fields and methods are public.
  - Lowering's own checks are ported too (static assertions, an export's `requires`, layouts in generic instances), since a program they reject has no HIR.
- **The reference:** `keel check --dump-hir` as it is. lexdiff's new `hir` stage cuts its output at the first diagnostic.
- **The differential** (`selfhost/hir-diff.ktest`): 0 differences on 2,349 programs, 71 fixed inputs and 2,000 edits. The first full diff differed on 3 programs, all ones that lowering itself rejects, and on nothing else.
- **BUG-0082 (S2, fixed):** `keel check --dump-hir` threw on inline asm. The dump's kind table had 26 names for 27 kinds; a `static_assert` now ties them.
- **BUG-0083 (S2, fixed):** the dump stopped with an internal error on a `test` block or `const _ = assert(...)`, reading a name neither has.
- **BUG-0084 (S3, fixed, keelc):** keelc's resolver bound a `use` inside a trait or impl in the module's scope, so a repeated one was "defined twice". The resolver diff found it in the full test run, once the new regression tests' fuzz seeds moved where seed 113's random edits land.
- **keelc builds alone under sanitizers:** with lowering added, an ASan keel needs over 4 GB to build keelc, and the asan-ubsan preset ran out of memory with other tests beside it. Alone it passes in 38 minutes, so `selfhost/build-keelc` is RUN_SERIAL in sanitized and coverage builds. In a clang debug build beside other tests it passed its 40-minute limit (13 minutes alone), so the limit is now 8x the proof tests' rather than 4x.
- **Speed:** `keelc hir` takes 0.75x the time of `keel check --dump-hir`, which also checks ownership. The bench lane gates it at 2x.
- **Mutations:** 12 of 13 caught: L1 to L4 and L6 to L10 in lowering and the checker, V1 to V3 on the two bug fixes (by their regression tests and the diff). L7, the instance depth limit moved by one, survived until the two depth-boundary inputs were added. L5, an `assume` lowered as exec rather than ghost, survives: the dump does not print a statement's mode. Two more were dropped before running as invisible the same way: a `trusted` block's flag, and the `_` for a nameless function (only test blocks are nameless, and they print their string).

**Decisions (project lead):** `--dump-hir` as the reference, unchanged; HIR validation (validate.cpp) left for S7.3, which consumes the HIR.

**Learned:**
- **A dump is only as strong as what it prints.** An `assume`'s ghost mode and a `trusted` block's flag never appear in `--dump-hir`, so no diff can see them. Two mutants there survived for that reason, and HIR validation in S7.3 is where they get checked.
- **A limit needs an input on each side of it.** No program in the repository nests generic instances 32 deep, so moving the limit by one survived until two generated chains, 31 and 32 deep, joined the fixed inputs.
- **Errors decide whether there is output at all.** The only first-diff differences were programs C++ refused during lowering. Porting a stage means porting the checks that stop it, not just the tree it builds.
- **A seeded random diff is only as fixed as its corpus.** Adding two regression tests added fuzz seeds, which moved where the resolver diff's edits land, and an edit found a keelc resolver bug from KEEL-113. Each new file is a new draw; a failure there is a find, not flakiness.
- **Rebuild the reference before measuring it.** The first bench run compared against a release keel two days old, without the dump fixes, and the line counts disagreed.

## 2026-12-03: KEEL-136 the type checker in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-136

**What:**
- **keelc's checker** (docs/architecture/13-bootstrap.md section 10): compiler/types without lowering, in Keel. It covers items and bodies, literals and deferred variants, generics and bounds, traits and impls, method calls, the layout, linkage and trusted-code rules, modes (modes.cpp) and exhaustiveness (exhaust.cpp).
  - `keelc check --std DIR FILE…` loads and resolves a program as `keelc resolve` does, then checks it.
  - About 9,800 lines: check.kl, exhaust.kl and types.kl, a hash-consed type table. Everything is proven and nothing is trusted.
  - Exhaustiveness needs 128-bit integers for `int`'s ±2^120. Keel has none, so `Int` is a biased value in two `u64` halves.
- **The reference:** `tests/tools/typedump.cpp` prints the C++ checker's result as text, with every type in full (`Pair#57<u8, bool>`, `T@0`), so the two sides' type numbers are free to differ.
- **The differential** (`selfhost/check-diff.ktest`): 0 differences on 2,337 programs, 65 fixed inputs and 2,000 edits. About 19,000 more edits over other seeds were clean by the end. The first diff of the finished port matched at once, except for the two C++ bugs below.
- **BUG-0080 (S1, fixed):** an impl of a trait with an error in its own declaration crashed `keel check` (`unordered_map::at`, or a segfault).
- **BUG-0081 (S1, fixed):** `map.nope`, or `set.empty` without its call, stopped `keel check` with an internal error: the checker reported a T0001 with no place.
- **Speed:** `keelc check` runs at 1.04x the C++ front end, resolver and checker's time. The bench lane gates it at 2x like the other stages.
- **keelc is built once per test run:** its build now takes 14 to 17 minutes and overran ktest's 600 s limit in each of the four diff tests that built it. A ctest fixture, `selfhost/build-keelc`, builds it once into the build tree, and the diff tests use that binary (`%{keelc}`).
- **BUG-0077's cause found:** the release preset failed `selfhost/build-keelc`, and the kept log showed 31 solver timeouts. Each obligation has 2 s of wall-clock time by default, and three tests proving at once on two cores use it up. keelc's keel.toml and the run tests' matrix now give 10 s, as the proof corpus does.
- **KEEL-139** filed: with every proof cached, keel still spends 13 minutes on keelc, building and keying queries that carry a fact for each of the Checker's 100 fields.
- **Mutations:** 13 of 13 caught, after two survivors got the fixed input they lacked: a negative bound in a missing range (`-128..=-1`), and `()` as a C parameter. C7, a lone `}` in an asm template accepted, is caught by the prover before the diff: keelc no longer builds. Both bug fixes are caught in each checker, by their regression tests and the diff.

**Decisions (project lead):** check now, lower later (KEEL-138); a new typedump tool as the reference; a hash-consed type table with types printed as text; keelc built once and shared by the selfhost tests; the prover's speed as a ticket of its own.

**Learned:**
- **Port function for function, and the diff is quiet.** The checker came over in the C++ order and shape, with only the data structures changed: vectors by slot instead of maps by pointer, runs instead of vectors. The first diff of 2,300 programs matched.
- **The differential finds the reference's bugs.** Both bugs were crashes in the C++ checker on inputs only random edits reach: a trait with a syntax error inside, and a member of a spec-only type. In each, the Keel side had to say what it does at a missing entry, and the C++ side assumed one.
- **A cache does not make a build fast.** All 4,573 proofs came from the cache and the build still took 13 minutes. Time a cached run before believing the cache covers the cost.
- **Measure before keeping a speed-up.** Walking each shared term once in `relevant` looked like the hot spot and changed nothing, so it was taken out.

## 2026-12-01: KEEL-113 the resolver in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-113

**What:**
- **keelc's resolver** (docs/architecture/13-bootstrap.md section 9): all of `compiler/resolve` in Keel, phase for phase: declare every module's items, resolve imports, find cycles, walk each item with a stack of scopes.
  - `keelc resolve --std DIR FILE…` loads a program as `keel check` does: the file, the prelude, and each std module used, read from DIR.
  - Definitions are made in the C++ order, so each has the same number on both sides, which the type checker port will rely on.
  - About 2,300 lines; keelc now proves 2,533 obligations, termination included, and trusts nothing.
- **The tree:** a node's `name` (a token) and `segs` (a path's length) carry names and paths. Generics, bounds and a `use`'s braced names are hidden nodes. The parse diff is unchanged.
- **The differential** (`selfhost/resolve-diff.ktest`): against `tests/tools/namedump.cpp`, identical on 2,316 programs, 43 fixed inputs and 2,000 edits. 18,000 more edits were clean during the port. The fixed inputs cover every diagnostic. Five programs run over a std directory of their own, for cycles, privacy through an import, nested modules and a module that imports itself.
- **Speed:** `keelc resolve` runs at 0.83x the C++ front end and resolver's time, and the bench lane gates it at 2x like the other stages.
- **BUG-0079 (S1, fixed):** the C++ resolver read its definition table at no definition for a type or pattern path like `shapes.D.A`, where another module defines `D` twice. That is an internal error in assertion builds and an out-of-range read in release ones.
- **Mutations:** 14 of 15 caught, after three survivors got the fixed inputs they lacked: a transposition-only suggestion, a module's own private item through its own name, and an import that isn't a member. R11 is equivalent: no two uses share a span, so the order of their targets never decides anything. The BUG-0079 fix (C1) is caught by both tests.

**Decisions (project lead):** three tickets in place of one (resolver, KEEL-136 types, KEEL-137 ownership); a new resolution dump as the reference; proofs of safety and termination, with agreement from the diff.

**Learned:**
- **Total reads beat loop invariants.** The first build had 70 proof failures, nearly all a `get` after a call on `self` that might have changed a length. Reads that answer "nothing" out of range (`getu`, `ent`) removed them all, and cost nothing the diff can see.
- **Proof found the C++ bug again.** As with BUG-0071, the Keel version had to say what happens when `member` finds a name defined twice and the path goes on, and the C++ one never had.
- **Where a tree puts things matters to more than its dump.** The C++ AST keeps an item's attributes inside the item, so an attribute's syntax error silences the item. keelc's tree has them as siblings, with the same dump. Only random edits found it.
- **Bytes are not text.** A test's name is a string literal, which may not be UTF-8, and the interner takes `str`. The definition keeps the span and prints the source.
- **A first-run match is not coverage.** The corpus agreed at once. Mutation found three rules no input reached.

## 2026-11-30: KEEL-132 std.map with owned values
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-132

**What:**
- **std.map holds values that own memory.** `HashMap<K: Hash + Copy, V>` keeps its keys and values in two dense `Vec`s, and KEEL-095's table, now the private `Table<K, usize>`, is an index from a key to its position. The model is `pairs(keys, vals, n)`, and the invariant `indexed` makes the index a bijection onto the positions.
  - `insert` moves a value in and the old one out.
  - `remove` moves the last pair into the removed one's place.
  - `get` returns `Option<&V>`, a loan of the value.
  - Nothing new is trusted but `Vec.replace`, which fits the 300-line budget exactly.
- **Tests:** a client proof with `Vec` values (`map-owned.kl`), and a run test whose values report their drops (each dropped once, ASan clean). Also 3,000 keys with a `Vec` each, grown in place, and `StrBuf` values.
- **Faster lookups:** `Table.get` returns the value from its probe loop instead of `find`'s position and a second read. The benchmark went from 1.16 to 0.94 instructions against C (it was 1.03 before the ticket). hashmap.c has the same layout, so the comparison stays like for like.
- **BUG-0078** (fixed): a bounded struct couldn't have a field of another bounded generic type.
- **KEEL-135** filed: binding a payload by reference through `&`, the language gap that decided the layout.
- **Time limits:** the proof corpus's per-command limit is now 600 s, run tests' twice that. cache-map.ktest took 197 s alone and run/map.kl 217 s under the suite's load, against 300. The map's corpus tests are split per file, and map-owned.kl, which the shared ones excluded, has cache, determinism and replay tests of its own.
- **Mutations:** 14 of 14 caught.

**Decisions (project lead):** dense values with an index, not a language change; `get` returns `Option<&V>` for every `V`; reference bindings as a ticket of their own.

**Learned:**
- **Solver instability can hide in an instance nobody built.** `keeps_homed` was fine for every table the old map had, and took 1 to 2 s or gave up, by seed, for `Table<u32, usize>`. One `assert` of the frame (`t[i] == s[i]` off the written slot) made it 17 ms on all eight seeds. When an instance is slow, time its query over several seeds before believing a single run.
- **A benchmark's C must follow the algorithm.** After the layout changed, the old C measured a different algorithm. Changing it first showed the remaining gap was keel's: a second read of the slot. That was what to fix.
- **A layer that returns a position invites a second lookup.** `find` then read the slot again; the old map's `get` did too, and it never showed, since it was one function. Returning what the caller wants from inside the loop removed it.
- **A mutation runner needs the environment its tests run in.** Without `HOME` there was no proof cache, and each run test re-proved its program at every compiler and level.

## 2026-11-29: KEEL-128 text as keys
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-128

**What:**
- **std.intern (std.intern(3)):** `Interner` gives each distinct text a `u32` id and owns the text, in one buffer; `StrMap<V>` adds a value per id. Lookup is by `str`, through a hash chain per hash value. Proven with nothing trusted: `get` is `None` only when no id has the text, and interning twice gives one id (`unique`). About 400 lines, 798 obligations in the client test, stable under 3 seeds; `run/intern.kl` passes on every compiler, level and sanitizer.
- **`Hash` and `Eq` for `str`:** FNV-1a with a spec (`fnv`, `text_hash`) in std.map, and byte equality in std.str, which is now `str`'s home module for impls. They're for views: `HashMap<str, V>` stays O0005, with a test.
- **The prover (vc.cpp), three general changes the interner needed:**
  - compared seqs and maps are one value (`same_handle`, as for structs), so `f(a) == f(b)` follows from `a == b`;
  - built seq terms state their facts inside quantifiers too;
  - map values have their type's range.

  Merging handles is sound only if nothing tells equal values apart, so element facts outside a seq's range, or off a map's keys, are no longer stated. `equal-values-soundness.kl` checks four ways it could go wrong.
- **Bugs:** BUG-0075 (a tail `match`'s drop flag undeclared) and BUG-0076 (`==` on strs didn't compile), both fixed, both C0001. BUG-0074, open: a contract's `r.is_ok()` tells the caller nothing until the code calls it too.
- **`Ord` for `str`** is KEEL-134: transitivity needs induction, which a law's generic proof can't do.
- **Mutations:** 22 of 24 caught. V4 and V8 (one guard each) are equivalent while the others hold; V3 and V5 are caught by the soundness test.

**Decisions (project lead):** no language change for text keys: an owning interner and `StrMap`, looked up by `str`.

**Learned:**
- **When a proof times out in a big context, read the query, not the code.** The interner's stuck obligations had three causes: an uninterpreted `is_ok`, a trigger that named `name(self, i)` where the goal had `text_at(b, sp, i)`, and a map value that could be negative. None was hard to fix once seen in the .smt2, and none could be seen from the Keel.
- **Extensional equality without congruence is half an equality.** Without the bridge, `a == b` gave no `f(a) == f(b)`, so any spec fn of a seq was opaque to equalities, a gap that every text proof would have hit.
- **Merging values needs every fact to be about the value.** An unguarded fact about a seq off its end was harmless while handles stayed apart, and became a proof of `false` once equal handles merged. The soundness test was written before the guards were trusted.
- **Generalize a lemma's computed arguments.** `padded_distinct(b, b + t, sp)` timed out and `padded_distinct(b, c, sp)` proves in milliseconds: the solver stops re-deriving `b + t`'s facts when the lemma never mentions them.

## 2026-11-29: BUG-0072 the JCC erratum in the time gate
**Wave/slice:** W7 · **Author:** Tom Tarpey · **PR:** BUG-0072

**What:**
- **The cause:** parse's 9% CPU-time gap was this Xeon's JCC-erratum microcode, which slows jumps on 32-byte boundaries. Keel's build had hot jumps there, and C's didn't.
- **The evidence:** cachegrind's cache and branch simulators showed the same work on both sides, the instructions were identical to the passing run, and the compiler from before this week gave the same times.
- **The fix:** `bench/run.py` builds both sides with `-Wa,-mbranches-within-32B-boundaries` on x86-64 for time runs. Parse went to 0.996. Users' builds are unchanged, as the project lead decided.
- **What's left:** sort keeps a gap of its own, 1.045 to 1.058 padded, from gcc's block placement of the identical loop (one backward `jmp` per iteration). That is BUG-0073, open.

**Decisions (project lead):** pad both sides in the bench; don't change `keel build --release`.

**Learned:**
- **A time gate on one machine measures that machine too.** Instruction counts were the anchor, since they hadn't moved. When time moves and instructions don't, look at the layout before the code.
- **Read the machine code for where a jump ends, not just what it does.** The two sift_down loops were nearly identical, instruction for instruction. Only the address of one `jmp` differed.
- **One layout experiment isn't evidence.** Sort's ratio ran from 1.011 to 1.058 across five ways of laying out the same code. That spread is the noise floor of a 5% CPU-time gate on this machine.

## 2026-11-28: KEEL-112 the parser in Keel
**Wave/slice:** W7 S7.2 · **Author:** Tom Tarpey · **PR:** KEEL-112

**What:**
- **keelc's parser** (docs/architecture/13-bootstrap.md section 8): all of `compiler/parse` in Keel, rule for rule, with the same recovery and messages.
  - It builds its tree bottom up in one arena, and `keelc parse` prints it as `--dump-ast` does, along with every diagnostic.
  - It is one binary with stage commands: `keelc lex`, `keelc parse`.
  - 1,564 obligations are proven, termination included, and nothing is trusted.
- **The differential** (`selfhost/parse-diff.ktest`): against the new `tests/tools/frontdump.cpp`, identical on 2,236 files, 20 edges and 2,000 edits. 27,000 more edits were clean during the port. The random editor now inserts parser-shaped pieces, and the edges reach the nesting limit in each place it applies.
- **The dump** shows a call's `type-args`, which it had left out. 7 syntax-freeze pins were re-pinned with approval; the trees were otherwise identical on all 122 files.
- **Speed:** `keelc parse` runs at 0.78x the C++ front end's time, and the bench lane gates both stages at 2x.
- **BUG-0071 (S1):** proving the parser's termination showed that the C++ parser's types, patterns, and impl and trait bodies recursed outside the nesting limit. 100 000 levels of any of them segfaulted `keel check`. Both parsers now bound them.
- **Mutations:** 17 of 18 caught. B3 is equivalent: an impl's header type is checked at the nesting limit before its body is.
- **BUG-0072, open:** the bench lane fails CPU time for parse (1.09) and sort (1.05) on this machine. Their instruction counts are identical to the run that passed, and the compiler from before this week gives the same times, so it is the host. The instruction gate passes.

**Decisions (project lead):**
- **Scope:** all of the parser, recovery included;
- **layout:** one binary with subcommands;
- **proofs:** safety and termination;
- **speed:** gated at 2x;
- **the freeze:** re-pinned for the dump change, with a note.

**Learned:**
- **Proving termination is a fuzzer that tries every input.** Three C++ recursions had no measure. Ten thousand fuzz runs a night never built a deep enough type, but the prover asked for a `decreases` on the first try.
- **Look before writing a file.** `tests/tools/parsedump.cpp` already existed, and I wrote over it without listing the directory. The tool was rebuilt from its tests, its strings and probes of its behaviour, then diffed against the saved old binaries until 13,386 runs agreed. Before writing a new file, check what is at that path.
- **Make the tree the dump's shape and the proof is easy.** Children are made before their parent, so the dump's recursion decreases on node ids. With depth passed as a parameter and every loop guarded by progress, no rule needed an `ensures` about the parser's state.
- **A label is written once, after everything that writes labels inside it.** The first bugs were labels interleaved with their children's (`Optionusize<>`). A path is copied to the end when a suffix must follow its children.

## 2026-11-28: BUG-0070 the hashmap benchmark back within 5% of C
**Wave/slice:** W7 · **Author:** Tom Tarpey · **PR:** BUG-0070

**What:**
- **The gap:** cachegrind, function by function, put it in std.map's `find` (797M instructions against C's 688M). The two probe loops' machine code showed why:
  - Keel's `match` tested the last arm's tag, which exhaustiveness already guarantees;
  - it copied the slot before testing it, so the key was loaded even for Empty slots.
- **The fix**, in cgen (09-codegen.md section 10): an unguarded last arm is the untested default, and a match on a reference with no guards reads through it. Hashmap is at 1.026 now, every benchmark is within the gate, and the instructions run is recorded.
- **Tests:** `run/match-codegen.kl` and a cgen unit test, and mutations M1 to M6, all caught.

**Learned:**
- **A gate that is measured only sometimes is no gate.** BENCH-002's instructions run had last been recorded before KEEL-095's final std.map changes. The time runs after them were within the gate, at 0.96 to 1.01, and the instructions gap hid behind noise.
- **The first safety argument for reading through `&T` was wrong.** It said a shared borrow keeps the place from being written. The real reason is narrower and stronger: with no guard, none of the program's code runs between the first test and the last binding. That argument covers `&mut` too, and it is why a guard, not mutability, decides.
- **Every mutation needs to compile.** `true || f(...)` inside `&&` fails `-Wparentheses` under `-Werror`, which tests nothing. M3 became the inverse test, and that was caught.

## 2026-11-28: KEEL-111 the lexer in Keel
**Wave/slice:** W7 S7.1 · **Author:** Tom Tarpey · **PR:** KEEL-111

**What:**
- **keelc/, the self-hosted compiler's first stage** (docs/architecture/13-bootstrap.md section 7): all of the lexer in 2,074 lines of Keel over eight modules. That covers tokens and both newline flags, the newline rule, every L0001 to L0004 diagnostic with its spans, labels, notes and help, and the literal decoders. `keel build` proves all 1,156 obligations, and nothing in keelc is trusted.
- **The differential** (`ctest -L selfhost`): `tests/tools/keel_lexdump` prints everything the C++ lexer produces, and `keelc-lex` prints the same, on:
  - every `.kl` in the repository and every lex and parse fuzz seed (2,235 files);
  - 14 fixed inputs at every limit;
  - 2,000 seeded random edits.

  During the port, 19,000 more random edits were clean. A control test checks that the comparison isn't vacuous.
- **The gates:** `keel audit --max-trusted 0` and `keel fmt --check` on keelc, in ctest; and in the bench lane, keelc-lex at most 2x the C++ lexer's time. It is 0.43x. `bench/selfhost.json` keeps the trend, and the benchmarks page shows it.
- **Two ownership bugs, found by building keelc and following up:**
  - **BUG-0066:** a false alarm in the drop checker of assertion builds (a struct's Copy field counted as moved);
  - **BUG-0068:** a real double drop. A field moved out through `&mut` and put back was dropped as it was put back. That was S1, in release builds since KEEL-091.

  The must-pass ownership cases now go through the drop checker unproven. BUG-0067, a program named `c` colliding with the C directory, is open.
- **BUG-0069, a flaky test:** `smt-replay/must_pass` measured the machine's load as well as the query. Its proven queries now get 20 s on both sides.
- **BUG-0070:** the bench lane failed on hashmap instructions, 1.127 against the 1.05 gate. It is older than this ticket, from KEEL-095's last std.map changes, and was missed because instructions weren't measured again after them. It was fixed next (see above).
- **Mutations:** 18, and 17 were caught. K11 is equivalent: a string's hex escape above 7F is always L0003, and a literal with a diagnostic is never decoded.

**Decisions (project lead):**
- **Scope:** all of keel_lex;
- **layout:** a `keelc/` package, with a ctest diff;
- **speed:** recorded, and gated at 2x.

**Learned:**
- **A differential sees only what is printed.** The first mutation run had six survivors:
  - one because the dump never printed a token's `first_column`;
  - five because random edits of a well-formed corpus never reached the edges: `65536u16`, `1__0`, `\u{110000}`, a surrogate other than U+D800, `\xFF` in a byte.

  The dump now prints every field, and fixed edge inputs sit beside the random ones.
- **A checker that runs only on what is built checks only what is built.** The drop checker runs in `keel build` after the proofs, and the ownership regress cases are `keel check` tests that don't prove, so it never saw them. `moves-refill-ok.kl` held a case that double-dropped in every release build. Running those files through erasure without proofs found it at once.
- **An ICE's first reduction can blame the wrong thing.** BUG-0066 looked like it needed an `ensures` on the constructor, but the case without one failed too. Diffing the KIR of the two reductions found that out quickly, and so did checking the claim itself.
- **Mutation anchors with leading indentation lie twice.** The substitution doubled the indentation, so `keel fmt --check` "caught" mutants the diff had missed (K8). An anchor is the code, not its indentation, in Keel as in Python.

## 2026-11-27: KEEL-110 self-hosting gap audit
**Wave/slice:** W7 S7.1 · **Author:** Tom Tarpey · **PR:** KEEL-110

**What:**
- **The audit** (docs/architecture/13-bootstrap.md section 6) inventoried the C++ compiler, 86 files and 44,349 lines, and mapped every facility it uses to Keel. The C++ is already arena-and-id shaped, so the port maps onto `Vec`s and `u32` ids. Seven gaps became tickets, KEEL-127 to KEEL-133, and the port tickets that need them now depend on them. The lexer port needs none.
- **Lexer blockers, closed here:**
  - **`StrBuf.push_u64` and `push_i64`,** with exact contracts (`decimal(n)`, `signed_decimal(n)`);
  - **std.fs, `read_file` and `write_file`,** in Keel over five C functions in the runtime;
  - **the two documented forms of `main`, which didn't exist:** `-> i32` and `(args: &[str]) -> i32`. Each argument is checked to be UTF-8, which CBMC proves equal to UTF-8's definition (RT-003).
- **The syntax freeze:** 122 files frozen in `tests/smoke/syntax-freeze/`, with each one's `--dump-ast` hash pinned, and keel-syntax(7) STABILITY.
- **BUG-0064 fixed:** a Z3 crash, and Z3 refusing queries with an `if` in a trigger.
- **BUG-0061 reproduced and fixed:** cvc5 corrupts the heap with solvers on several threads at once, upstream cvc5/cvc5#10256. It showed under load, about 1 run in 25 of the stress test, so the cvc5 checks are now serialized.

**Decisions (project lead):**
- **Proof policy:** safety is proven everywhere, and trusted code is audited, with a per-stage `--max-trusted` budget (0% for the lexer and parser);
- **trees** are index arenas, with recursive types through `Box` ticketed (KEEL-129);
- **the syntax** is frozen now with a CI guard, and no four-week wait;
- **the lexer blockers** are closed in this ticket.

**Learned:**
- **Manual-first left promises unbuilt.** Two `main` forms and three std.io functions were documented and never tested, so nothing noticed they didn't exist. The audit found them by compiling small probes of what a compiler needs, not by reading the docs.
- **A trigger is checked where it is written, not where it ends up.** Substituting into a lemma's `ensures` can put an `if` into a pattern. The fix belongs where terms are made (`Logic::make`), not at each place that writes a trigger. And a library that returns null on error has to be checked part by part, not just at the end.
- **Spec helpers are opaque to clients.** `decimal`'s base case first went through a private `no_bytes()`, so a client that revealed `decimal` still couldn't know `decimal(42).len`. Writing the case inline (`seq.of([d])`) fixed it.
- **A proof at half its timeout is a flaky test.** `digits_into`'s invariant took 1.1 s, and under `-j2` the run tests failed. Under the ASan preset's load, smt-replay and a must_fail test flaked on it too.
  - **The cause:** a slice of an array, `seq.of(buf[i..20])`, is a fresh sequence after each write to `buf`, so an invariant over it needs extensional reasoning at every step.
  - **The fix:** state the invariant element by element against `decimal(n)`, and compare the slice once, after the loop. That brought it from 1.35 s to 0.4 s under 4x load.
  - **And:** an array literal (`seq.of([d])`) in a spec function that is unfolded inside a quantifier cannot be proved yet, so `decimal` is built on `decimal_digits`, whose empty case gets its type from the return type.

## 2026-11-26: KEEL-095 std.map: a proven hash map
**Wave/slice:** W6 S6.2 · **Author:** Tom Tarpey · **PR:** KEEL-095

**What:**
- **std.map (std/map.kl) is a hash map proven against a spec `map<K, V>`:** `new`, `len`, `contains`, `get`, `insert` and `remove`, with exact contracts on `view()`. It is about 600 lines of Keel on std.vec, with nothing trusted, and about 250 obligations for each instance a program uses.
- **The design:**
  - open addressing with linear probing;
  - tombstones for removed keys;
  - a table twice the size past three quarters full;
  - every full slot records its key's home.
- **The invariant:** no key twice, every key reachable from its home without an empty slot, each recorded home right, and `used` the model's key count, fewer than the slots. It is proven by about twenty induction and frame lemmas over the slot sequence.
- **The `Hash` trait:** `hash`, and `same` with the law that it is `==`. Impls for every integer type (Fibonacci hashing) and `bool`.
- **Bounds on struct and enum type parameters** (`struct HashMap<K: Hash, V>`), because the invariant hashes keys:
  - **Checked late.** Each type argument is checked once all bounds are known, in the bounds of the generic it was written in; literal and constructor instances are checked too.
  - **Usable in the invariant.** The struct's own generic invariant may call a bound's method: lowering gives it the trait's signature for `T`.
- **Smaller additions:**
  - `m.len` for spec maps;
  - `num.rem`;
  - the hashmap benchmark now runs std.map against the same algorithm in C (ratio 0.96);
  - std.map's corpus files have their own cache, determinism and replay tests, for ktest's per-command limit.

**Decisions (project lead):**
- `same` must be `==`, by a law;
- the table grows;
- `len` is added to std.spec;
- the slots live in a Vec and are proven;
- keys and values are `Copy` for now;
- struct bounds are allowed.

**Learned:**
- **`%` by a symbolic size makes a proof nonlinear,** and Z3 gave up on lemmas that only needed congruence. Recording each key's home in its slot took `%` out of the probe-path proofs. Hiding it behind another module's spec fn (`num.rem`) took it out of the rest. Through keel's API, Z3 also gave up where the binary proved the same `--smt-out` text instantly (BUG-0062).
- **Extensional equality is not identity.** A lemma about `model(s.update(i, x), n)` cannot be applied by induction, because each written `s.update` is a fresh sequence. Passing the updated sequence `t` with its element-wise relation (`updated(s, t, i, x)`) made every frame lemma prove at once. The same trap appeared in a loop over `&mut self`: `self.slots.view() == s0` does not carry `unique(s0)` over. The fix was a `&self` search (`free_slot`) and one write outside any loop.
- **Nested quantifiers loop.** "Every slot from the home to d is not empty", written as `s[at(home, d)]`, triggered itself through new index terms. Restated over pairs of existing slots with `@trigger(s[i])`, it is cheap.
- **A match on a result does not reach `is_ok()` contracts.** Contracts written as `match result { Ok(_) => ..., Err(_) => true }` link to a caller's `match`.

## 2026-11-26: KEEL-093 std.str: proven strings
**Wave/slice:** W6 S6.2 · **Author:** Tom Tarpey · **PR:** KEEL-093

**What:**
- **Strings prove.** Until now every `str` operation was V0011.
  - **The model.** A `str` is a sequence of bytes, as a slice is, and a literal's bytes are facts.
  - **Validity.** Every `str` is valid UTF-8. The fact is std.str's own `utf8`, applied to the string, so there is one definition, written in Keel. It stays opaque outside std.str until revealed, so it costs nothing where unused.
  - **V0016.** `s[i..j]` is a `str`, with both ends proven at character boundaries. `--paranoid` checks them at run time.
- **std.str (std/str.kl) is proven Keel, about 730 lines and 300 obligations:**
  - comparison and search: `eq`, `starts_with`, `ends_with`, `find` and `find_str`;
  - trimming;
  - `char_len` and `char_at`;
  - `from_utf8`;
  - `parse_u32`, `parse_u64` and `parse_i64`, against `decimal_value` and `signed_value`;
  - `StrBuf`, with validity as its struct invariant.

  Only `bytes` and `unchecked`, two views, are trusted.
- **The acceptance:** examples/parse_u32.kl proves against the decimal specification.
- **Changes around it:**
  - `use std.str` no longer hides the type `str`;
  - a `str` is a reference for O0006, and a reborrow through a local that borrows only from the first parameter may be returned;
  - counterexamples show strings as literals;
  - keel lsp stops re-proving std's own functions on every edit;
  - two bugs fixed and one recorded (BUG-0058 to BUG-0060).

**Decisions (project lead):**
- the prover knows the bytes and the UTF-8 law;
- slices prove their boundaries;
- code points are reached by index stepping, since there are no iterators yet;
- `parse_i64` takes an optional `-` only.

**Learned:**
- **Validity is easiest to prove as a recursion,** and easiest to use as a local fact. `valid_from` (a whole character, then valid after it) makes `from_utf8`'s checker a direct transcription: one unfolding per iteration. `at_lead`, proven by induction, turns it into the local fact everything else needs: a byte that is not a continuation byte begins a whole character, and a boundary follows it. With those two, each function's proof was a lemma call or two.
- **One definition, stated by the prover, not restated.** The prover asserts `utf8(h)`, the application of std.str's spec fn, rather than its own copy of UTF-8's rules. A copy could disagree with std's, and would put quantifiers on every string in every program.
- **A spec's slice must not be trusted to be valid.** In a specification, `s[1..2]` of "é" exists and has bytes. If those bytes were facts, every `str` being valid would make it contradictory, and `assert false` would prove. Its facts hold only where the ends are boundaries; `str-spec-slice.kl` keeps it that way.
- **Generic std code is proven only where it is used.** `StrBuf.push_str` "proved" in std.str's own check because nothing instantiated it. Its first instance found three real gaps:
  - `Vec.push`'s `is_ok` is std.result's function, opaque from std.str until called from code;
  - a seq written as `before + seq.of(s)[0..k]` would not carry an invariant;
  - each `buf[0..n]` in a spec is a fresh slice.

  std.str's tests now instantiate everything generic.
- **Every std module a program imports is checked again in that program, even from the cache.** That is 330 ms for std.str in release, and 2 s in a debug build, which broke the LSP's 1-second target. Its own functions now skip it.
- **Sanitized builds need more time with std.str in the corpus.** Each corpus file that imports std.str proves its 300 obligations in every cache and determinism run. Under ASan, three of those tests passed 300 s, so sanitized builds now get 900 s for the proof tests. The spec-slice soundness test needs no std.str, so it no longer imports it.
- **One crash in a nightly run (BUG-0061),** `free(): invalid pointer` on parse_u32 with `--stability 5 --cross cvc5`, did not reproduce in about 40 reruns. The obvious suspect, cvc5's "valid until the next call" string buffers, turned out to be thread-local in its library. It is recorded as open, with sanitizer runs of the cross lane as the next step.

## 2026-11-26: KEEL-061 benchmarks against C
**Wave/slice:** W6 S6.3 · **Author:** Tom Tarpey · **PR:** KEEL-061

**What:**
- **bench/** has six benchmarks. Each is a proven Keel program and the same algorithm written by hand in C:
  - std.slice's `sort`, `insertion_sort` and `binary_search` (as KEEL-092 deferred them here); `sort` is also measured against C's `qsort`;
  - a ring buffer with a struct invariant;
  - a decimal parser that refuses numbers too big for a `u32`;
  - an open-addressing hash table, since std has no map yet.
- **The data and the check.** Each pair generates its data with one xorshift64 from one seed, and prints a checksum of its work. `bench/checksums` checks in every build that all of a benchmark's programs agree.
- **`bench/run.py`** measures CPU time (the fastest of N interleaved runs, pinned with `--cpu`) and instructions executed (cachegrind, `--measure instructions`). It reports Keel / C and fails above `--max-ratio`. `--record` adds a passing run to bench/history.json.
- **`tools/ci/lane.sh bench`** is the 5% gate, run on a quiet machine. Nightly CI runs it with 1.15 as a report, and uploads the numbers.
- **The site's Benchmarks page** charts the history: one chart per measure, the 1.05 limit drawn, and the latest run as a table.
- **The C backend now declares every function `KEEL_FN`** (`static`, unused allowed), except what C outside the file may call by symbol.

**Results** against the same algorithm in C:

| Benchmark | Instructions (exact) | CPU time (one run) |
|---|---|---|
| sort | 1.022 | within 1.05 |
| sort against `qsort` | 0.802 | within 1.05 |
| insertion | 1.001 | 0.45 |
| search | 0.984 | within 1.05 |
| ring | 0.952 | within 1.05 |
| parse | 0.929 | within 1.05 |
| hashmap | 1.004 (1.27 before the linkage fix) | within 1.05 |

**Learned:**
- **Keel's code was C's code, but every function had external linkage.** GCC inlines a function called once only if it is `static`. So the hash table's lookup stayed a call returning an `Option` through memory, at 27% more instructions than C. One word, `static`, closed the gap.
- **Timing on a shared 2-CPU sandbox varies about ±5% between runs**, in both directions. A 5% timing gate there is a coin toss. Three things made the numbers usable:
  - the child's CPU time, from `wait4`, rather than wall time;
  - the fastest of N runs rather than the median, since noise only ever adds time;
  - instruction counts, which are exact and say what the backend controls.
- **Insertion sort runs at half C's time with the same instruction count.** GCC lays out the branches of the two loops differently. Equal checksums show the work is the same.
- **A test harness's own mutants must be valid code.** The mutation helper keeps the original's indentation, so Python anchors written with their indentation produced files that did not parse. Every test "caught" them. The runner now compiles each mutated Python file before testing it.
- **A program that finishes in a millisecond can be measured as zero CPU time under load.** The fixtures now do real work, and the harness refuses a cost of zero.

## 2026-11-25: KEEL-043 proof stability and the cvc5 cross-check
**Wave/slice:** W6 S6.3 · **Author:** Tom Tarpey · **PR:** KEEL-043

**What:**
- **cvc5 1.3.1 as a second solver**, through its C API in process (compiler/smt/src/cvc5.cpp). It passes the same 56-query conformance suite as Z3, and law SMT-006 checks that the two never give opposite verdicts on generated queries, bit-vectors and quantifiers included.
- **Optional at build time.** cmake/KeelCvc5.cmake finds it through `CVC5_ROOT` (`KEEL_CVC5=AUTO|ON|OFF`). Without it, a stand-in gives no backend, and the cvc5 tests register only in a keel built with it. `tools/ci/lane.sh deps` downloads the pinned static release and checks it against its SHA-256.
- **`keel prove --stability n`** proves every obligation again under seeds 1 to n, without the cache. An obligation whose verdict changes is W0100, whose note lists the seeds.
- **`keel prove --cross cvc5|z3`** gives every obligation to both solvers, and prints a summary line on stderr. A proof one solver refutes is an internal compiler error (exit 3), with both verdicts and the query's SMT-LIB to replay.
- **keel.toml `proof.solver = "cvc5"`** proves with cvc5, in `keel prove` and `keel lsp` alike, with cvc5's id in the cache keys. `keel --version` names cvc5 when it is there.
- **The nightly lane `cross`** (tools/ci/cross_check.py, nightly.yml) proves std, every example and the proof corpus with `--stability 5 --cross cvc5`. It fails on any W0100 or disagreement.

**The acceptance run.** It covered 117 inputs and 4,593 obligations, each under 6 seeds and with both solvers:
- **0 flaky proofs, 0 disagreements.**
- 71 obligations cvc5 could not decide in the time, and 1 Z3 could not; both are counted, not failures.
- examples/parse_u32.kl fails as expected, because it needs string proofs (KEEL-093). The script records that.

**Mutation testing:** 42 mutants, of the backend, the engine, the driver, keel.toml and the LSP's choice of solver. 39 were caught, two of them only after new tests:
- C11: a resource limit must be reported as "timeout", as Z3 does.
- P13: a disagreement must show the second solver's counterexample.

The other three are triaged:
- the seed (C13) has no observable effect;
- an empty `or` (C14) is never built, because the logic IR's builders simplify it;
- dropped triggers (C15) change only speed.

**Learned:**
- cvc5's C API has no error returns: a misuse prints "cvc5: error" and exits the process. So the translation must build only terms cvc5 accepts, and must give up before calling cvc5 rather than after.
- Its static release's CMake config names its static dependencies (cadical, picpoly, gmp) bare, so the build gives them imported targets of its own.
- A refusal written as `ok = !ok || …` turns a failed check into a pass. `--cross yices` crashed until a by-hand try caught it, before any test existed.
- smt-replay/must_pass failed once under the full suite at -j8 and passed alone: load, as with the SMT-003 flake noted under KEEL-102.
- An optional dependency reaches the ledger: a build without cvc5 registers no `cvc5/` tests, so the ledger checker skips those names in such a build, and checks them in one with cvc5.
- GCC's release build warned (`-Wmaybe-uninitialized`, an error with -Werror) on `Project{..., .proof = {}}` once `proof::Options` held a `std::function`. A false positive: the test now builds the Project member by member.

## 2026-11-25: KEEL-105 agent kit
**Wave/slice:** W6 S6.3 · **Author:** Tom Tarpey · **PR:** KEEL-105

**What:**
- **keel-agents(7) rewritten** for an agent with no other source. It covers:
  - the loop, and the exit statuses;
  - the rules;
  - the commands;
  - the JSON fields to read;
  - a table of the usual fix for each V code;
  - how contracts read precisely;
  - a syntax cheat sheet that is one program, proven, tested and formatted by the manual's tests.
- **`keel guide`** prints it as Markdown, embedded at configure time as keel-errors(7) is, without its front matter or test tags. It takes no arguments.
- **AGENTS.md** from `keel new` is now generated from the page: a pointer to `keel guide`, then its THE LOOP and RULES word for word, so the two cannot disagree. `examples/chek/AGENTS.md` was regenerated.
- **Every command is built:** `keel help` lists no wave any more.
- **BUG-0057 fixed (S1, unsound):** `+% -% *%` in contracts and ghost code were mathematical, so `assert(w +% 10 == 260)` proved for a `u8`. They now wrap at their operands' machine type, as in code; on `int`, or on two types, they are T0001.
- **BUG-0056 fixed:** the Pages workflow built the site without the keel it has needed since KEEL-101. The site was rebuilt for publishing.

**The trial** (the acceptance). Three fresh agents, each given only the keel binary and `keel guide`, with no access to the repository, took one ticket each:
- `clamp` with an exact contract (4 obligations);
- `index_of_max` with a loop and its invariants (14);
- a bounded stack with a struct invariant, `push` and `pop` with full contracts, and a test (20).

Each finished, and each first draft proved; each agent also broke its code on purpose and found keel's counterexample clear. I checked the three results independently: they prove, their tests pass, they are formatted, and nothing is trusted. Their findings, every one now in the guide:
- **Commands missing:** `keel run`, `fmt --check`, `keel new`, the proof cache, and what a silent `--diag=json` success looks like.
- **Contract rules unstated:**
  - that several `ensures` all hold;
  - what `old(e)` covers;
  - how tightly `==>` and `forall` bind;
  - what `i` is in a `for` invariant;
  - whether `expect` is proven;
  - what `--explain`'s `x@2` and `%t@1` are.
- **Syntax only guessed:**
  - a struct of two fields;
  - an array field, and `[0; 16]`;
  - `else if`;
  - `==` on `Option`, and bare `Some`.

**Decided with the project lead:** fresh subagents for the trial; the page as Markdown; compact, and all tested.

**Why this way:**
- **The template is derived, not written twice.** AGENTS.md is the page's own sections, so the rules an agent finds in a package are the guide's.
- **The cheat sheet is a test.** An example that does not prove would teach an agent wrong syntax; this one cannot drift, since the manual's tests prove it, run its test and check its layout.
- **Fresh agents,** because an agent that already knows Keel tests nothing about the guide.

**Learned:**
- **Writing the guide's example found an unsound bug** (BUG-0057). The first assert anyone wrote with `+%` in it failed, though it was true, and the false version proved. The proof corpus used wrapping only in code.
- **Agents guessed well, and said where they guessed.** Every guess was right, which is a sign the syntax is regular. But a right guess is luck, so each one became a sentence of the guide.

## 2026-11-25: KEEL-104 SARIF renderer
**Wave/slice:** W6 S6.3 · **Author:** Tom Tarpey · **PR:** KEEL-104

**What:**
- **`--diag=sarif`** (keel-diagnostics(5) SARIF): one SARIF 2.1.0 log on stdout, for code-scanning tools such as GitHub's. It is for `keel check`, `prove`, `build`, `fmt` (one log for all its files) and `doc`.
- **What a log holds:**
  - one run of keel;
  - a rule per code used, with its keel-errors(7) title, its default level and a `helpUri` to its entry on the docs site;
  - a result per diagnostic: its message with notes, counterexample and help; its primary location; its labels as `relatedLocations`; and `properties` with the parts for tools.
- **Paths:** relative to `SRCROOT` (the package's root, or the working directory), absolute `file://` URIs outside it, and `KEELSTD` for std's sources.
- **Refused (exit 2, nothing on stdout):** `run` and `test`, whose programs print on stdout; `new`, `explain`, `audit` and `lsp`; and `--dump-*`, `prove --explain`, `fmt --check` and `doc --open`, which print text.
- **The acceptance:** output validates against the OASIS SARIF 2.1.0 schema, vendored in `tests/smoke/diag`. It is checked on the fixture, on random bytes, and in every driver test.
- **Laws:** SARIF-001 (each result is its diagnostic, with the JSON lines' regions) and SARIF-002 (any bytes give one valid document; batches add up) are properties. SARIF-003 is the schema and the links; SARIF-004 the commands.
- **Mutation testing:** 21 mutants over the renderer, the anchors, the driver and the JSON fix: all caught, the first time.
- **BUG-0055 fixed:** `keel fmt --diag=json` printed a header and summary per file. `JsonLog` now gathers its files into one stream, as `SarifLog` does (law DIAG-008).

**Decided with the project lead:**
- check, prove, build, fmt and doc take it; the rest refuse;
- paths relative to `%SRCROOT%`;
- the OASIS schema vendored, validated with jsonschema;
- everything in each result;
- links to keel-errors(7) on https://keel-lang.vortixwave.com/, the published docs site.

**Why this way:**
- **One document means one writer.** keel fmt formats each file with its own SourceMap, so `SarifLog` takes batches and writes once. Anything else that prints on stdout is refused rather than mixed in. Doing this showed that `--diag=json` had the same problem, so it is fixed the same way (BUG-0055).
- **The renderer knows no file system.** A `locate` function from the driver says where each file is, so the diag library stays below the driver, and its tests give it a lambda.
- **Anchors are computed, then checked against the page.** `errors_anchor` copies Python-Markdown's heading ids. `diag_sarif_rules_link_to_manual` renders keel-errors(7) with the site's own Markdown, and finds every one of the 62 codes' anchors there.
- **The docs URL is a CMake cache variable** (`KEEL_DOCS_URL`), so a fork can point its logs at its own site.

**Learned:**
- **A contract test that sees one batch cannot see a batching bug.** The JSON schema checker checked the line structure, but only of the fixture, rendered once. BUG-0055 lived because no test ran a machine format over several files.
- **The site is behind,** and could not have caught up: its deploying workflow (pages.yml) still ran the site lane without the release keel it has needed since KEEL-101 (BUG-0056, fixed). The site is rebuilt and ready to publish.
- **A module file named with a space** (`ip v4.kl`) is an invocation error, not a diagnostic, so it reaches no log. That is right, but it made a first test print nothing.

## 2026-11-25: KEEL-102 keel lsp MVP
**Wave/slice:** W6 S6.1 · **Author:** Tom Tarpey · **PR:** KEEL-102

**What:**
- **`keel lsp`** (keel-lsp(1)): the Language Server Protocol 3.17 over stdio. It provides:
  - **diagnostics** on every edit, for every file of the project;
  - **proof status per function,** as a code lens (`proven in 12 ms`, `proven (cached)`, `failed: V0006 (+1)`, `trusted: not proven`, `not proven: fix the errors first`) and as a notification of its own, `keel/proofStatus`;
  - **hover** with the declaration, contracts and `///` comment, a variant's enum, a local's type;
  - **go to definition,** across modules;
  - **formatting** by keel fmt;
  - **rename,** checked by compiling the renamed project.
- **Projects:** a file is its package (the nearest keel.toml, when it is under `src/`) or alone. Open files are compiled from the editor's text, the rest from disk. A bad keel.toml is its D diagnostic on the open file.
- **Background proving:** a worker thread proves 150 ms after the last change, with keel prove's options and disk cache. A new edit cancels it before its next obligation (`proof::Options::cancel`, new).
- **The acceptance:** on every example, the proof status of an edit comes within 1 s. It comes well within that on the debug build. `regress/lsp/timing.ktest` holds it (10 s under sanitizers).
- **A VS Code sample** in `tools/editors/vscode`: a manifest for `.kl` files, `extension.js` starting `keel lsp` through vscode-languageclient, and a `keel.path` setting. A smoke test checks it against the manual.
- **Laws:** LSP-001 (JSON) and LSP-002 (positions) are properties; LSP-003 renames every definition of every example to a fresh name and checks each result as keel check does.
- **Mutation testing:** 35 mutants over JSON, positions, the index, rename, diagnostics, proving and the requests: all caught. Two survived at first:
  - **A bad Content-Length:** the test's bad length failed anyway, for want of a body. It now has a misreadable length with exactly the bytes the misreading wants.
  - **Publishing an interrupted run:** no test let an edit arrive while a proof ran. `stale.ktest` now does, with lemmas the solver gives up on after 300 ms each.

  Four were rewritten because the first versions did not compile (an unused variable or function is an error).

**Decided with the project lead:**
- the ticket's five features, plus rename;
- proving after each edit, after a pause, cancelled by the next;
- the package's disk cache, shared with keel prove;
- a minimal VS Code extension directory.

**Why this way:**
- **`keel_lsp` is above the driver,** as the layer table always had it. So the driver reaches it through `Toolchain::lsp`, which main.cpp sets: the composition root chooses the server as it chooses the solver.
- **The whole front end on every change.** It is fast enough on every example, so incremental compilation was not needed for the MVP. The worker builds its own CompilerContext from a snapshot of the texts, so the threads share no compiler state, and one mutex guards the server's own.
- **Rename is checked, not trusted.** The index of names is built from what the passes already record, and may have gaps (a struct pattern's field names, for now). So a rename is compiled before it is answered: a new error, or any name bound elsewhere, refuses it. A gap can refuse a rename, never make a wrong one.
- **Tests drive the real binary** through a scripted client, `tests/regress/lsp/client.py`. Its scripts read as transcripts, and its goldens print paths as `<dir>` and solver times as `N`.

**Learned:**
- **The rename law found a gap at once:** the names in `use a.b.{x}` were in no index, so renaming `mean` in examples/stats would have missed one. It is now refused by the check as well as fixed in the index.
- **A test name with `;` never ran.** The semicolon guard (core_test_names_have_no_semicolon) caught it. When it ran, it found a real bug: an offset inside an emoji counted the emoji's bytes as characters. LSP-002 now also tries offsets inside characters.
- **`let _ = ...` declares a name with no symbol;** asking for its definition crashed the first version of the server (an internal error, exit 3). The index now leaves `_` out.
- **SMT-003 failed once more, unexplained,** in the clang preset with three tests sharing the cores. Rerun alone, four times, it passed. Its log was lost again: the rerun overwrote it, which is what the earlier entry warned against. The presets script now copies ctest's logs aside when a run fails, so the next one keeps its seed.
- **A malformed UTF-8 lead byte must not swallow a line break.** LSP-002 found it: a lead promising four bytes before a `\r`. Now a sequence is one character only when its continuation bytes are really there.

## 2026-11-25: KEEL-101 keel doc
**Wave/slice:** W6 S6.1 · **Author:** Tom Tarpey · **PR:** KEEL-101

**What:**
- **`keel doc [--private] [--open] [-o dir] [file.kl | package-dir]` and `keel doc --std`** (keel-doc(1)): HTML pages from each module's declarations, contracts and `///` comments, styled by the docs site's own stylesheet.
- **The pages:** index.html lists the modules with their item counts and a first sentence; there is one page per module with its entries and anchors; style.css is the site's.
- **What is documented:** public items, in source order; with `--private`, all of them, the others marked private.
  - fns, spec fns (with their bodies, which are their meaning), lemmas (without proofs);
  - structs (public fields, the invariant, "and private fields"), enums, aliases with `where`, consts;
  - traits with laws, laws without `by`;
  - methods as `Vec.push`, and trait impls.
- **Marks:** `trusted`, `extern "C"`, `compiler-written` (keel-audit(1)'s rule), and file:line.
- **Comments** are read as a Markdown subset: paragraphs, `code`, emphasis, strong, `- ` lists, fenced code and links (web, relative or anchor only). All else is escaped text.
- **std's API is on the site** at api/std/, the acceptance: the site lane builds it with `keel doc --std`, and the site has an API tab.
- **Mutation testing:** 25 mutants over the renderer, the Markdown subset and the command: all caught. Four were rewritten because the first versions did not compile (an unused variable is an error).

**Decided with the project lead:**
- the site job builds keel and runs `keel doc --std` (nothing generated is committed);
- public items, and `--private` for all;
- a Markdown subset for comments;
- trusted, extern and compiler-written marks with the source line, and nothing from proving.

**Why this way:**
- **Declarations come from keel fmt's printer,** on copies of the items without their bodies, so an entry is formatted source and cannot disagree with it.
- **keel doc only parses.** Documentation of code that does not prove yet is still useful, and the pages need nothing a later pass decides. Marks come from syntax for the same reason.
- **A library of its own,** `doc` on top of `fmt`, added to the layer table and the architecture diagram together.

**Learned:**
- **DRV-001 again:** a command that writes needs the random-command-line law to send its output somewhere harmless. `keel doc -C <dir>` would write `<dir>/.keel/doc`, so DRV-001 now gives `doc` a scratch `-o`. (A `/.keel` left by `build` runs with `-C /` from an earlier day was there already, and is not this.)
- **The help test named an unbuilt command,** and needed a new one each time one was built; it now checks `lsp`, the last.

## 2026-11-25: KEEL-100 keel fmt
**Wave/slice:** W6 S6.1 · **Author:** Tom Tarpey · **PR:** KEEL-100

**What:**
- **`keel fmt [--check] [paths]`** (keel-fmt(1)): files, directories searched at any depth (hidden ones skipped), or with no paths the package of the nearest `keel.toml`.
  - It never writes a file it is not sure of. It parses its own output and checks it is the same tree, holds the same comments in the same order, and formats to itself. If not, that is exit 3 with nothing written.
  - A file with errors is left alone (exit 1) while the others are formatted. `--check` lists what would change and exits 1.
- **Rule 16, comments.** One on its own line goes above the item, statement, field, variant, arm, contract, loop clause or impl member after it. One at the end of a line stays at the end of that construct's last line, or after an opening brace. One before a closing brace stays inside it. Anywhere else is F0001, the new formatter code, and the file is not touched. An enum whose variants carry comments goes one variant per line.
- **Rule 17, blank lines.** One kept where there were any, inside blocks, structs, enums, impls, traits and matches. None after `{` or before `}`.
- **Rule 18, 100 columns.** In order, for a line too long:
  - an item's body or rule moves to the next line, if it then fits;
  - a top-level chain of the loosest of `<==>` `==>` `||` `&&` breaks after each;
  - the longest top-level list goes one element per line;
  - each piece is broken again.
  End-of-line comments and `///` lines do not count.
- **The repo is fmt-clean,** which is the acceptance. std, examples, tests/run, tests/proofs/must_pass and all 50 tested manual examples were formatted, and the ctest `keel_fmt_repo_is_clean` keeps them so in every preset.
- **Laws FMT-001 and FMT-002.**
  - FMT-001: comments are kept in order, with the same program, and formatting again changes nothing; on generated programs with comments inserted, 90% keep all of them.
  - FMT-002: breaking keeps the program, is stable, and every line ends up within 100 columns. 10k cases each.
- **`KEEL_IMPLEMENTED_WAVE` is now 5.** W4 and W5 were finished but their manual examples were not ctests. All 53 pass now. KEEL-125's report said its manual example was tested by the manual tests; it was run by hand, and is a ctest only from now.
- **Mutation testing:** 23 mutants over the printer's comment and blank-line layer, the line breaker, the lexer's comment collection and the command. All caught; one, F15 (the item-head break as a last resort), first survived and got its own case in `regress/fmt/long_lines.ktest`.

**Decided with the project lead:**
- comments on their own line and at a line's end, elsewhere refused;
- one blank line kept where you left any;
- the outermost list one per line;
- the fmt-clean scope is std, examples, run, must_pass and the manual.

**Why this way:**
- **Comments are claimed by position, as each container is printed,** not threaded through the AST. The AST stays comment-free for every other pass. The printer's trial layouts can claim twice, since claiming is a pure function of positions. A comment nothing claims is found for free: it is still unclaimed at the end.
- **Line breaking is a pass over the printed text, by tokens,** not a pretty-printing document built by the printer. The printer stays the one PARSE-001 has proved. Keel's newline rule makes the pass safe: a break after an operator or inside brackets always continues the statement.
- **Breaking after the operator, not before:** the question offered "before", but keel-lexical(7) NEWLINES makes a line that starts with `-`, `*`, `&` or `!` a new statement. So the manual says after, and says why.

**Learned:**
- **Generics need no parser in the breaker.** The canonical layout already tells them apart: `Pair<u64, u64>` touches, `a < b` is spaced. So a comma inside `<...>` never splits a parameter.
- **The program-mutation tool read claims a line at a time.** Once a contract's `match` and broken chains spanned lines, it began mutating specs, and one weakened ensures survived. Claims now run over the lines indented under them. 4 triage entries for `assert`s, which now have lines of their own and are not mutated, were dropped, and the rest remapped by token alignment.
- **The architecture doc promised `use` sorting,** which the manual never did. It is not done, and the doc says so.
- **A command that writes needs every test that runs commands at random to know it.** DRV-001 builds random command lines from every command's name and some real files of the repo. Once `fmt` was implemented, it reformatted `tests/regress/types/T0001.kl` in place during a test run; the stale fuzz seed showed it. DRV-001 now puts `--check` after a `fmt`, so it still runs fmt on everything and writes nothing. The file was restored.

**Limitation:** a line made only of an inline `if` with blocks (rule 7) has nothing for the breaker to break, so it can stay over 100.

## 2026-11-25: KEEL-125 const generic parameters
**Wave/slice:** W5 S5.2 · **Author:** Tom Tarpey · **PR:** KEEL-125

**What:**
- **Const parameters** (keel-generics(7) Const parameters): `const N: usize` in a generic's parameter list, on fns, structs, enums and impls, beside type parameters.
  - `N` is a `usize` in code and contracts, and may be an array's length, in a type (`[u8; N]`) or a repeat (`[0; N]`).
  - A const argument is a number, a `usize` const or a const parameter: `Buf<64>`, `Buf<SIZE>`, `first::<3>(&a)`.
  - It is inferred as a type argument is: from an array argument's length, from what is expected, from a struct literal's array field.
- **Per value:** each instance is checked, compiled and proven for its number. In its proof `N` is a literal, so a contract can hold at one length and fail at another, and the failure names the instance (`B<3>`, `push<64>`). cgen names instances `Buf_64`.
- **Refused, T0001:** a const parameter of another type; an array length of arithmetic (`[u8; N + 1]`); a const parameter as a type; a type where a length goes or the reverse; a const of another type as an argument; a length that cannot be inferred ("a const argument of this call cannot be inferred"); a number past `usize`. Assigning to `N` is T0006. The old P0002 for `const` in a parameter list is gone; a const parameter without its type or its name is P0002.
- **The acceptance:** the manual's `Buf<const N: usize>`, with its invariant `len <= N`, checks, proves and runs at 2 and 64. `run/const-generics.kl` runs a fuller program through every compiler and sanitizer configuration.
- **BUG-0054, found on the way:** a generic struct's invariant never proved, whatever its parameters. It was lowered once and checked against the generic type's field accessors (`%W<T>.len`), never the instance's. Invariants of generic structs are now lowered per instance.
- **Mutation testing:** 30 mutants planned. 27 are caught and one is equivalent (L4: without `hir::close_instances` every instance's field and payload types are still interned, by the type checker as it checks the fields and patterns that reach them; the unit test checks `close_instances` itself). Two found code that did nothing, removed rather than kept: L3, a second `subst` on the invariant's `self` type, which `raw_def_type` already substitutes; and T9, a kind check on an inferred const argument, which inference can only bind to a length. Four needed rewriting or a better test first: H1, H2 and R1 did not compile as first written; H3 survived because the unit test's own expected value interned the type it looked for; T10 survived because the test's literal still let `N` be inferred from its field; F1 because the runner's test pattern missed the fmt golden.

**Decided with the project lead:**
- `usize` only;
- an array length is a literal, a const or a const parameter on its own (`N + 1` later);
- a const argument is a literal or a named const (or a const parameter);
- on fns, structs, enums and impls.

**Why this way:**
- **A length is a type.** `TypeKind::Const` holds a number, and every array's length is its `params[1]`: a `Const`, or in a generic the const parameter's `Param`. A const parameter is then just a parameter, at its place in the list. Instances, `unify`-based inference, substitution and hash-consing needed no special case: `[T; N]` unifies with `[u32; 3]` and binds `N` to `Const(3)`. Keeping the length only in `len` would have needed a second kind of parameter everywhere types are walked.
- **Per-instance invariants** rather than a generic invariant with its parameters filled in at each use, because that is what a generic function's body already does, and it fixed BUG-0054 for type parameters too.

**Learned:**
- **The prover's field accessors are named after the type.** So anything lowered once for a generic and read by the prover must be in the instance's terms; BUG-0054's class.
- **Passes after lowering cannot intern types,** but an instance's field type is a nested substitution (`[u8; N]` in `Buf<64>`). `TypeTable::substituted` looks it up and `hir::close_instances` makes sure it is there. Before this, the VC and cgen replaced only a field whose whole type was a parameter, which a `[T; 2]` field would have broken too.
- **A `Param`'s name was not part of its key,** so the first one interned at an index named them all: messages said `[u8; T]` for `[u8; N]`. The name is now in the key; substitution still reads the index.
- **Under `-j8` load** eight solver-heavy tests timed out on an unchanged tree; at `-j3` and `-j4` they pass. The presets run at `-j3`.
- **The proofs lane's program mutants (VC-002) found two specs too loose** in the new must_pass file: `Buf.new` did not say its data is zeroed, and `count` only bounded its result. Both are pinned now. A third, `sum` starting at index 1, is triaged `weak`: its ensures is a bound.
- **`fuzz_seeds_are_current` failed once,** in the first release run of the presets, and passed alone and in a full release rerun. Nothing in the suite writes into the test tree; the cause was not found.

## 2026-11-24: KEEL-088 @bitvector proof mode
**Wave/slice:** W5 S5.2 · **Author:** Tom Tarpey · **PR:** KEEL-088

**What:**
- **`@bitvector`** on a fn or lemma (keel-proving(7) BIT-VECTOR PROOFS) proves the whole function in exact bit-vectors: `&`, `|`, `^`, `!`, the shifts, the casts and wrapping are the machine's, not uninterpreted. The obligations are the usual ones (overflow V0003, cast V0010, division V0009, shift V0015, contracts, loops, termination), each stated over bits.
- **Contract arithmetic stays mathematical.** Each `int` value is held as a wider bit-vector, wide enough for every value it can take. The width comes from an interval worked out over the integer types and literals it is built from. So `x + (a - 1)` and `result - x` are exact, and a ghost `int` local is allowed when its interval is bounded.
- **Callers see the contract as always.** Outside `@bitvector` a bit operator in a contract is still only a value of its type. A caller that must prove a bit-op `requires` is itself `@bitvector` (`page_of` in the tests); one that only uses an `ensures` need not be (`count_both`).
- **The logic IR** gets a `Bv` sort with widths up to 127, `BvApp` over SMT-LIB's bit-vector functions, literal folding, extend and extract. The printer, normalizer, evaluator and Z3 bridge all handle it. A name used at two widths, or a function taking bit-vectors, is ill-formed.
- **Refused:**
  - `@bitvector` on a non-fn, an extern fn, a non-lemma spec fn, with arguments, or with a non-scalar parameter or result is T0001.
  - Quantifiers, arrays, slices, structs, enums, strings, seqs, sets, maps, unbounded `int`s, recursive or hidden spec fns, and builtins are V0011, each with its own reason.
- **The acceptance:** `proofs/must_pass/bitvector.kl` proves popcount (32-bit by an explicit bit sum, 64-bit from two calls, and by a loop), is_aligned, align_up, align_down, flags and a branch-free abs, in 43 obligations in under a second. Without the attribute, 14 of its postconditions don't prove.
- **Counterexamples** show a signed type's value as the two's complement of its bits.
- **SMT-005,** a new law: a random bit-vector term's value by keel's evaluator, Z3's and the printed SMT-LIB's agree.
- **Mutation testing:** 33 mutants over logic, smt, vc, types and proof, all caught in the end. L5 and V2 were rewritten because the first versions did not compile. L8, V3, V7, V14 and V16 survived the first run; each is caught by a strengthened unit test or a new proof test.

**Decided with the project lead:**
- the whole function in bit-vectors, not a block or a single obligation;
- integers and bools only;
- the default model left as it is;
- popcount's contract as an explicit bit sum.

**Why this way:**
- **Exact wide bit-vectors for `int`** rather than mixing sorts through `bv2nat`/`nat2bv`. The mixed encoding was tried first; Z3 ran for over five minutes on popcount and was stopped. Intervals give every `int` a finite width, so the whole query is one theory. That refines "integers and bools": an `int` is allowed exactly when it is bounded.
- **Whole function** keeps one rule for each function. The obligations, counterexamples and cache all work as before.

**Learned:**
- **Width is the cost.** A 64-bit popcount against a 64-term sum took about 3 s and 64-bit `%` alignment about 20 s. The tests and the manual use 32-bit popcount (64 from two calls) and the mask form of alignment, with a 32-bit `%` lemma. The manual has a cost note.
- **`__int128` needs `__extension__`** under -Wpedantic.
- **GCC -O2 calls an `optional` built by a nested ternary "maybe uninitialized"** (release preset, -Werror). A helper with plain returns, `joint`, is clean on both compilers.
- **A spec fn using `>>` can't prove its own termination** without @bitvector; the must_fail recursive spec uses `/` and `%`.
- **Mutation testing found four gaps in the proof tests,** each closed with a test: a mixed-sign comparison (`below`), an if whose branches need different widths (`pick`), an `int` argument whose interval its parameter must take (`double`), and a shift bounded at exactly the width (`shift_all`).

**Limitation:** a ghost `int`'s counterexample value is shown as its raw bits.

## 2026-11-24: KEEL-087 keel audit
**Wave/slice:** W5 S5.4 · **Author:** Tom Tarpey · **PR:** KEEL-087

**What:**
- **`keel audit`** (keel-audit(1)) checks the program as `keel check` does, then lists what the prover takes on trust:
  - `trusted fn`s (`trusted spec fn`s too), `trusted { }` blocks, `assume`s and `extern "C"` fns;
  - each call of std.mmio's `at`, a `device address`;
  - std's `trusted struct`s.
  - Each entry has its file, first line, kind, function and code lines.
- **The ratio.** A code line has more than whitespace and a `//` comment, and a line inside two entries counts once.
  - The program's ratio comes first; then the std modules it uses, with std's own.
  - std's bodyless trusted functions are marked compiler-written. Their C, 221 lines of cgen, is reported but in no ratio.
- **Options:**
  - `--json`.
  - `--max-trusted <p>`: exit 1 when the exact ratio is above `p`.
  - `--std`: audit all of std through a generated root that uses every module.
- **The ticket's acceptance:** std is 49 of 1072 code lines trusted, 4.6%. `regress/audit/std.ktest` holds it under 5% with `--max-trusted 5`.
- **The C size** is counted by CMake at configure time from cgen.cpp's `TRUSTED` and `DEVICE` regions, markers included, the same count as the budget tests; std.ktest checks that they agree.
- **Mutation testing:** 21 mutants, 20 caught and 1 equivalent.
  - A5 is equivalent: every trusted std function today has no body, so "compiler-written" and "in std" agree.
  - Planning them showed three gaps, closed before the run: a ratio exactly at the threshold (D1), `--std --max-trusted` judging std and not the empty program (D2), and `--std --json` without a program (A13).

**Decided with the project lead:**
- every code line of a trusted item counts, contracts included;
- the program and std reported apart, with `--std` for all of std;
- compiler-written C listed but in no ratio;
- each `mmio.at` call listed.

**Why this way:**
- **Over the AST with the resolution,** not the HIR. HIR has only what was instantiated, so an unused generic trusted fn would vanish from the audit, and `--std` needs all of std.
- **A set of lines per file** makes "counts once" true by construction.

**Learned:**
- **`file(STRINGS)` drops empty lines,** so the first CMake count disagreed with awk's. It reads the file and counts newlines between the markers now.
- **ADL found `std::quoted`** for a helper named `quoted` taking a `std::string`. Renamed to `json_string`.
- **A `use std.result` root does not parse:** `result` is a keyword in that place. The prelude's modules are every program's anyway, so `--std`'s root leaves them out.

## 2026-11-24: KEEL-086 bootable hello kernel in QEMU
**Wave/slice:** W5 S5.4 · **Author:** Tom Tarpey · **PR:** KEEL-086

**What:**
- **examples/kernel/hello** is now a package that boots: `keel.toml`, `boot.S`, `link.ld` and `src/main.kl`.
  - `qemu-system-x86_64 -kernel` starts it through multiboot 1, it prints `hello from keel` over COM1, and QEMU exits with status 33; after a panic, 35.
  - `boot.S` (82 lines with its comments) maps 1 GiB, enters long mode, calls `kmain`, and writes QEMU's `isa-debug-exit` port.
  - The Keel side, `serial_init`, `put` and `write_all`, is proven over two trusted one-line functions, `outb` and `inb`.
  - The old file used W6 features (`loop`, `-> never`, `@may_diverge`, `str` indexing). It was never built and didn't follow the package layout (`main.kl` outside `src/`).
- **A CI lane,** `tools/ci/lane.sh boot <preset>`, run by the Linux jobs. It builds the example with that preset's keel, boots it with a minute's limit, prints the serial output into the log, and fails unless it is `hello from keel` with status 33. That is the ticket's acceptance criterion, in the log.
- **Tests:**
  - `boot/x86_64-hello.ktest`: gcc and clang at -O2.
  - `boot/x86_64-hello-panic.ktest`: a false trusted contract, caught by `--paranoid`, reaches the handler.
  - `proofs/examples.ktest` now proves the kernel and examples/uart.kl, so macOS, without QEMU, still proves both.
  - The `boot` label needs both QEMUs; `lane deps` installs qemu-system-x86.
- **The tutorial,** keel-examples(7) TUTORIAL: A BOOTABLE KERNEL, walks through the four files. Its driver excerpt is checked with the manual's W5 examples.
- **Mutation testing,** in the kernel rather than the compiler, since the ticket changed no compiler code: 13 mutants, 12 caught.
  - K4 is equivalent: mapping 2 MiB instead of 1 GiB changes nothing while the kernel lies in its first 2 MiB.

**Decided with the project lead:**
- multiboot 1 via QEMU's `-kernel`, not multiboot2 through a GRUB ISO, which the ticket had said;
- `isa-debug-exit` to end QEMU;
- port I/O through two trusted asm functions, not a std module.

**Why this way:**
- **Multiboot 1 with the header's addresses** lets QEMU load the 64-bit ELF that `keel build` makes, with nothing after `keel build` and no GRUB, xorriso or mtools in CI. QEMU refuses a 64-bit ELF otherwise, which was checked before asking.
- **An exit status** tells CI a kernel finished, rather than inferring it from silence and a timeout. A panic's different status shows in the same place.

**Learned:**
- **One loaded image.** With the multiboot address fields the loader copies the file as one contiguous image, so the script keeps constants and data inside the first output section. The mutant that moved `.rodata` out broke the GDT load at -O2.
- **The kernel needed nothing from keel** that KEEL-084 and KEEL-085 had not built. This is the first ticket of the wave with no compiler change.

## 2026-11-24: KEEL-085 std.mmio: Reg<T>
**Wave/slice:** W5 S5.3 · **Author:** Tom Tarpey · **PR:** KEEL-085

**What:**
- **`std.mmio`** (std.mmio(3)), a new std module:
  - `Reg<T>`, one device register of `u8`, `u16`, `u32` or `u64`. `read` and `write` are each one volatile access of that width.
  - `mmio.at(addr) -> &R`, a `@repr(C)` register block at a device address, which must be proven non-zero and aligned.
- **Compiler-written,** like std.vec's Vec. A `Reg<T>` is C's `struct { volatile T v; }`: T's layout, so a register block is an ordinary `@repr(C)` struct checked by its `_Static_assert`.
  - The C sits between `DEVICE BEGIN` and `END` in cgen.cpp. With std/mmio.kl's contracts it is 45 trusted lines, and a test holds it to the ticket's 50.
- **Nothing to model.** A trusted call without `ensures` is already a fresh value at each call, so a read is a value nothing is known about and a write changes nothing the proof sees. No change to the VCs was needed; `proofs/must_fail/mmio.kl` holds the three traps a driver must not fall into.
- **`size_of` and `align_of` of a type parameter** (keel-layout(7)). `at`'s contract needs `align_of::<R>()`.
  - The checker accepts a query on a type that mentions a parameter. Lowering substitutes each instance's argument, and reports T0001 at the program's own non-generic call when the instance's type has no C layout. So "R must be @repr(C)" came for free.
- **examples/uart.kl rewritten** as a proven 16550 driver with no trusted code (`put`, `write_all`). `tests/boot/riscv64-virt-uart.ktest` copies it into a kernel that prints a line on qemu virt's serial port.
  - The old example used W6 features (`str` indexing, `@may_diverge`), so the new driver bounds its wait with a `tries` count.
  - It was skipped by the KIR corpus test until now; it lowers now (re-pin: 137).
- **Mutation testing:** 21 mutants, 20 caught and 1 equivalent:
  - H2 is equivalent: a Reg needing a drop decides nothing, since no program holds one by value.
  - L3 survived the first run: no test went through generic code of the program's own before reaching `at`. A wrapper `device<R>` now does, and the error must land at the program's call.

**Decided with the project lead:**
- compiler-written `Reg`, not a volatile intrinsic with Keel bodies;
- `u8` to `u64` only;
- `mmio.at` callable anywhere, with a checked address;
- the UART driver booted on qemu virt.

**Why this way:**
- **A struct of one volatile T,** not a volatile pointer cast at each access. The volatility lives in the type, so no access through a `Reg` can lose it, and the layout is T's by C's own rules.
- **Widths only.** One volatile access of a struct may be split by the C compiler, which a device can notice; integers of the register's width are what devices have.
- **The address claim stays the one unproven fact.** That `0x1000_0000` is the UART is not a property of the program; `mmio.at` is where it is made, once per device.

**Learned:**
- **Instances are shared.** A second non-C type was needed in `mmio-at.kl`, because the wrapper's instance at the same type was the one the direct call had already made, and it reported nothing new.
- **Prove the test can fail.** Stripping `volatile` from the emitted C by hand showed gcc merging the two loads into one before the test was trusted to catch G1.
- **A guard that greps for a word in a file of comments** matched the comments. The boot test's "no trusted code" check looks for declarations and `asm(`, and was checked against the virt kernel, which has both.

## 2026-11-24: KEEL-084 freestanding targets, CBMC-verified runtime
**Wave/slice:** W5 S5.3 · **Author:** Tom Tarpey · **PR:** KEEL-084

**What:**
- **Two freestanding targets,** `freestanding-x86_64` and `freestanding-riscv64` (keel-build(1) TARGETS), from `--target` or keel.toml's `build.target`.
  - x86_64 builds with `-m64 -mno-red-zone -mgeneral-regs-only`; riscv64 with `clang --target=riscv64-unknown-elf -march=rv64gc -mabi=lp64d -mcmodel=medany`. Both add `-ffreestanding -fno-stack-protector -fno-pic`.
  - Without a linker script the build is one relocatable `.o`. With keel.toml's `linker_script` (and `boot`, assembly linked first) it is a static `.elf`, made with `-nostdlib -static`.
  - `keel new --target freestanding-*` writes an exported `kmain` and a `@panic_handler`. `keel run` and `keel test` refuse a freestanding target.
- **What a freestanding program cannot use** is the new code C0003, at its first place, once per kind: `fn main()`, `std.io`, and a local of the program's own whose type holds a `Vec` or a `Box`, through fields, payloads and type arguments.
- **`@panic_handler fn on_panic(msg: str, at: str)`** is one exec fn of that signature, not generic and not a method (T0001 otherwise).
- **The freestanding runtime,** `rt/keel_rt_free.c`, holds `memcpy`, `memmove`, `memset`, `memcmp` and the four panic entry points. A panic calls the handler once through `keel_panic_hook`, which the generated C defines, then halts; a panic inside the handler halts at once.
- **CBMC proves the runtime** (RT-001, RT-002, the ledger's first Bounded rows):
  - `tests/cbmc/mem.c` states each memory function's C11 meaning over every length up to 6 and every content, every overlap for `memmove`.
  - `tests/cbmc/panic.c` checks the hook is called once with its strings, a panic never returns, and a second panic does not call it again.
  - Bounds, pointer, overflow and unwinding assertions are all on, and `cbmc/rt-must_fail.ktest` plants three bugs the harnesses must find.
- **A kernel that boots.** `tests/boot/` builds a riscv64 package with a linker script and boot code and runs it on `qemu-system-riscv64 -machine virt`. It prints over the UART; built with `--paranoid`, a false trusted contract trips a bounds check, its `@panic_handler` prints, and qemu exits 3.
- **CI:** `lane.sh deps` installs `cbmc` and `qemu-system-misc` (cbmc by brew on macOS). Under `KEEL_CI=1` a missing cbmc, or a missing qemu on Linux, is a configure error rather than a skipped test.
- **BUG-0053**, found by hand: `keel run --target` suggested `--target`, because build's options were offered as did-you-mean candidates for commands that refuse them.
- **Mutation testing:** 44 mutants: 42 caught and 2 equivalent. Four first written did not compile, from unused variables, and were rewritten.
  - B4 is equivalent: clang's bare-metal riscv driver links with ld.lld even without `-fuse-ld=lld`.
  - G5 is equivalent: std's Vec code is reached only through one of the program's own Vec locals, which come first.
  - Planning them showed three gaps, closed before the run: `keel run` of a freestanding package (D2), a `Box` reached only through a type argument (G4), and no SSE register at `-O2`, where gcc vectorizes without `-mgeneral-regs-only` (B3).
  - PH6 survived the run: the test's `spec fn` also had the wrong signature. A `spec fn` and a `lemma` of the handler's exact signature now catch it.

**Decided with the project lead:**
- no heap on freestanding targets for now;
- an optional `@panic_handler`, else halt;
- an object file, or an ELF when keel.toml names a linker script.

**Why this way:**
- **The handler gets strings, not a struct.** `(str, str)` needs nothing from std, and the C runtime already has both as `keel_str`s to pass. A program prints them through its own UART code.
- **C0003 is cgen's, reported by the codegen pass.** Only cgen knows what the C will need (a main, io, malloc). Reporting through `ctx.diags` renders it with every other diagnostic, at the place it starts.
- **The halt is the runtime's, not the handler's.** A handler that returns, or panics, still ends in a halt, so `_Noreturn` holds whatever the program does. The harness proves it.
- **An object by default.** A kernel's link is its own business (memory map, entry, sections); keel produces the parts and links only when told how.

**Learned:**
- **CBMC cannot end an infinite loop.** `keel_halt` calls `keel_cbmc_halt` under `__CPROVER__`, where the harness checks its claims and ends the path. Without it, unwinding assertions fail on the very loop that is the point.
- **ktest's EXPECTs apply to the last RUN only,** so three checks in three RUNs looked like one. They became one RUN, each result labelled.
- **A test that cannot fail is not a test.** The first SSE check passed with and without `-mgeneral-regs-only`, because gcc at `-O1` emitted no SSE for that kernel. Checking the flag's absence by hand first showed the gap; the test now builds at `-O2`.
- **The linker's build-id note lands before `.text`** at the script's load address unless the script drops it, so the x86_64 test's script discards `.note*`, as kernels' scripts do.

## 2026-11-24: KEEL-083 layout attributes
**Wave/slice:** W5 S5.2 · **Author:** Tom Tarpey · **PR:** KEEL-083

**What:**
- **`@repr(C)`** structs and fieldless enums (keel-layout(7)).
  - Their fields are C-layout types: integers, `bool`, raw pointers, non-empty arrays, other `@repr(C)` types. They are not generic and not empty.
  - They cross the C ABI by value and behind pointers (keel-trusted(7) THE C ABI). Asm operands stay scalars.
- **`@packed` and `@align(N)`.**
  - Packed needs `@repr(C)` and never meets `@align`.
  - A packed struct may not hold an `@align` type, even transitively, as Rust's E0588.
  - A reference to a packed field is refused.
- **`@section(".name")` and `@naked`.**
  - `@section` goes on fns and consts. A placed const becomes a `used` static object with a C constant initializer.
  - `@naked` is a trusted fn of operand-free asm, compiled as basic asm.
- **`size_of::<T>()` and `align_of::<T>()`** are literals filled from `hir::layout` after lowering, so the prover, the evaluator and C all see the same number.
- **`const _ = assert(cond)`** is evaluated at compile time: T0013 when false, naming both sides of a comparison.
- **The law** (LAYOUT-001):
  - Every `@repr(C)` typedef carries a `_Static_assert` of Keel's size and alignment, and every one is emitted, used or not. So every build is a differential test against the C compiler.
  - `regress/cgen/layout-law.ktest` adds 600 random packed, aligned, nested and array-holding types under gcc and clang.

- **Mutation testing:** 41 mutants, all caught. C5 (`naked` dropped) survived the first run, because at -O1 a leaf function needs no prologue anyway. The freestanding test now compiles at -O0 and checks no `ret` follows.

**Decided with the project lead:**
- `const _ = assert(size_of::<T>() == 8)`;
- `size_of` of C-layout types only;
- fieldless 4-byte `@repr(C)` enums;
- `@repr(C)` structs by value and by pointer across the ABI.

**Why this way:**
- **Layout checked by the C compiler on every build.** Keel computes the numbers and the C compiler proves them. A disagreement stops the build where it starts, not in a driver at run time.
- **`size_of` only of C-layout types.** Keel's own layout of a `Vec` or a plain enum is free to change, and a constant would freeze it.
- **Packed beside aligned refused,** not guessed. The two C compilers do not even agree whether it deserves a warning.

**Learned:**
- **The random law found what the examples missed.** gcc warns, under `-Werror`, when a packed struct holds an explicitly aligned one; clang does not. That became a rule. The emitted `aligned(1)` counted as explicit too, so a no-op `@align(1)` is no longer emitted.
- **Inserting a case into a list of fall-through cases** made arrays C-ABI by value (`abi_type`). KEEL-081's `extern.kl` caught it at once.
- **Know a test script's scratch files before redirecting into its directory.** `run_matrix.sh` writes `out.txt` in its working directory, so redirecting its output to `out.txt` there made it "print something else".

## 2026-11-23: KEEL-082 inline assembly
**Wave/slice:** W5 S5.2 · **Author:** Tom Tarpey · **PR:** KEEL-082

**What:**
- **`asm(template, operands...)`** (keel-trusted(7) INLINE ASSEMBLY): trusted-only, of type `()`.
  - Operands are `in`/`out`/`inout`, each with `(reg)` or a named register, and `clobber`.
  - Each operand is a C ABI scalar, and each output a writable place.
  - Registers are identifiers, named once and not also clobbered.
  - An asm in a contract or an `assume` is refused.
- **Templates:**
  - `{n}` and `{}` refer to operands, in written order with clobbers not counted, and `{{`/`}}` are braces.
  - Every other `%` is doubled for GNU, so `outb %al, %dx` works as the manual writes it.
  - `hir::split_asm` is shared by the checker and the backend.
- **C:**
  - `__asm__ volatile`. Every in's value is computed first, and named registers become register variables declared together right before the asm, so no call clobbers them.
  - Operands are renumbered to GNU's outputs-first order. Outputs are `"=r"`/`"+r"` locals copied to their places afterwards.
- **Proof:** each output place gets a fresh value. The trusted block's rule covers the rest.
- **Ownership:** a new KIR `RvalueKind::Asm` reads the ins and inouts and is assigned to each output place (`regress/kir/asm.ktest` golden).
- **Freestanding compiles:** `keel_rt.h` includes `<stdlib.h>` only when hosted. The kernel example (outb, sti, cli, hlt) compiles with `-ffreestanding -Werror -pedantic` under gcc and clang, and a riscv64 one (wfi, rdcycle, ecall with `a0`/`a7`) under clang `--target=riscv64-unknown-elf`.
- **Mutation testing:** 26 mutants, all caught. On the first run:
  - `volatile` and the clobbers survived until a golden of the emitted C (`regress/cgen/asm.ktest`) was added.
  - The HIR validator's output check survived until a unit test built the bad tree.
  - A mutant removing a VC `written_through` for asm outputs survived because it is redundant: every place a `&mut` reaches is already unknown after a trusted block. The call was removed.

**Decided with the project lead:**
- `{}` placeholders;
- register variables for named registers;
- `clobber("memory")` opt-in;
- acceptance by compiling the emitted C freestanding now, with the image left to KEEL-084.

**Why this way:**
- **Placeholders over GNU's `%0`.** Users write registers as the assembler documents them (`%al`), and operand order is Keel's written order rather than GNU's outputs-first numbering.
- **Register variables** work on gcc and clang for any register on both architectures, where constraint letters exist only for a few x86 registers. They are safe only if nothing runs between their setting and the asm, so they are declared last.
- **Copied outputs.** Every output goes through a local, so a field, an element or `*p` place behaves like a local, and the C compiler sees only scalars.

**Learned:**
- **The architecture layers caught a shortcut.** types may not depend on lex for string decoding, so the decoder moved into hir (`hir::string_bytes`), and cgen's copy went.
- **SMT-003 failed once, unexplained.** It failed in the asan-ubsan preset while three tests shared the cores, and its output was overwritten before it was read. Rerun alone, six more times under ASan, and for 1500 cases in dev, it passed. It is in the class of BUG-0024 (rare, not flaky) or of Z3 under load (the BUGS entry for its libz3 leak). Next time, keep the failing log and seed before rerunning anything.
- **Never run two mutation runners at once.** They mutate and build the same tree. A second run started while the first held a mutant built against it, and the overlapping results had to be re-run.
- **Run tests must print in an observable order.** A store through `*p` and a later memory-clobbered store to the same cell both landed before the first print.

## 2026-11-23: KEEL-081 extern "C" FFI
**Wave/slice:** W5 S5.1 · **Author:** Tom Tarpey · **PR:** KEEL-081

**What:**
- **`extern "C" fn`** (keel-trusted(7) EXTERN C): a C function declared by its symbol, with an optional contract and no body. It is a trusted fn whose body is C: its `requires` are proven at calls, its `ensures` assumed, and it counts as a writer for KEEL-080's pointer rule.
- **In C, an extern binds by asm label.** It is a prototype under the usual mangled name with `__asm__(KEEL_SYM("write"))`, so a header's own prototype of `write` never conflicts with Keel's types.
- **`@export("name")`.** The function keeps its mangled body, which Keel calls directly. C calls a wrapper named `name`, which checks each `requires` at run time in every build mode (`panic: requires of name broken by its C caller`, exit 101). Each such `requires` must be `hir::runnable`, the paranoid-assert predicate, moved from erase into the HIR library.
- **The C ABI** is integers, `bool`, raw pointers to those, and `()` as a result. Everything else is T0001, with a hint to pass a raw pointer. `...` is P0002.
- **Attributes** are parsed on every item (`ast::Attr`). `@export` is the only meaning so far: listed future attributes are T0001 "not available yet", others "unknown attribute".
- **Libc `write` is called** from the manual's example (`run W5`) and from `run/extern.kl` across the whole C matrix, sanitizers included.
- **A real C file calls an export** (`run/export-from-c.ktest`): the calls that keep its `requires` pass, and the one that breaks it stops with 101.
- **Mutation testing:** 28 mutants, all caught. On the first run T16, an extern inside an impl, survived until a case was added, and T5's mutant had not compiled (an unused variable) until it was rewritten.

**Decided with the project lead:**
- general attribute syntax, with `@export` only;
- scalars and raw pointers as the ABI;
- export `requires` checked at entry;
- no variadics.

**Why this way:**
- **An entry check, not a ban.** Exports with preconditions are the common case (a length, a non-zero divisor). Nothing proves C's side, so the check is the only sound option short of forbidding `requires`. Keel's own calls are proven and skip it.
- **Asm labels over matching C's types.** Keel's `*u8` is not libc's `const void*`. Binding by symbol keeps keel's types and any included headers independent. `__USER_LABEL_PREFIX__` covers platforms whose symbols start with `_`.
- **Not-yet attributes are errors, not ignored.** A silently ignored `@repr(C)` would give a wrong layout without a word.

**Learned:**
- **Parsing new syntax surfaces old examples.** `examples/uart.kl` used `@repr` and `@may_diverge`. They were parse errors that the examples test tolerated; now they are type errors. The test now tolerates the explicit "not available yet" message only.
- **ktest compares stdout only.** Panic text goes through a file into stdout, with its path cut to the file name.

## 2026-11-22: KEEL-080 trusted fn, trusted blocks, assume, raw pointers
**Wave/slice:** W5 S5.1 · **Author:** Tom Tarpey · **PR:** KEEL-080

**What:**
- **`trusted fn`** (keel-trusted(7)): the body is compiled but not proven, never transparent, and callers assume the contract. A user's trusted fn needs a body; only std's may leave it out.
- **`trusted { ... }`** blocks with `assume P`. After a block, what it wrote is unknown, its `assume`s hold, and nothing else from inside it is kept.
- **Raw pointers.** `*T` and `*mut T` are Copy, comparable and storable anywhere, and borrow nothing. Their operations are trusted-only, T0011 elsewhere: `*p` (Copy `T`), `p.add(n)`, the casts, and `slice_from_raw(_mut)`. In C they are `T*`, `(p + n)` and `uintptr_t` casts.
- **Trusted code is still type-, ownership- and borrow-checked.** `--paranoid` keeps its checks there. `run/paranoid-trusted.ktest` closes KEEL-059's acceptance: a trusted fn with a false `ensures`, built by `keel build --paranoid` itself, traps with exit 101.
- **What a pointer may write** (BUG-0051, found before closing). A write through a pointer to a local proved the local unchanged. Now every local whose `&mut` a function takes, and every `&mut` parameter's target, is unknown after each trusted block and each call that may run trusted code. That set is closed over the call graph.
- **Mutation testing:** 21 mutants, 20 caught. G1, the `uintptr_t` in address casts, is equivalent, since `usize` is pointer-sized. Five survived the first run:
  - **V1, L2, V3:** the tests lacked a must_pass trusted block with an unprovable operation, and a trusted fn called from a contract. V3 also found BUG-0052: a trusted block's tail expression was never walked.
  - **V7:** every wrapper trap passed the pointer itself, so the older argument-reach rule (BUG-0035) hid the writer rule. The new traps pass the address as a `usize`.
  - **V9:** equivalent to L2's guard, and removed: a verified writer may be expanded, since its trusted calls expose the caller's locals as they run.

**Decided with the project lead:**
- **Pointer types anywhere, operations trusted-only.**
- **A block's writes unknown, its assumes held.**
- **The minimal operation set.**
- **Trusted code still ownership-checked.**
- **Address-taken locals unknown after trusted code,** rather than leaving it to the trusted code's promise.

**Why this way:**
- **Verified code can carry pointers.** Passing pointers between trusted functions then needs no ceremony, and the danger stays in the few lines that dereference.
- **A block's one contract is its `assume`s.** Everything learned inside it would otherwise leak into the proof unreviewed.
- **Exposed locals are a syntactic over-approximation.** It is cheap, needs no alias analysis, and loses facts only about locals that were mutably borrowed and only after trusted code. std's own bodyless trusted fns are exempt, or every `Vec` push would forget everything.

**Learned:**
- **Probe each path a new write can take before trusting a rule.** The block rule read as complete and missed every write that names no variable. Four short must_fail traps (same block, later block, trusted callee, verified wrapper) showed it.
- **A trap must fail only because of the rule it tests.** Four traps passed the pointer they wrote through, and an older rule made them fail without the new one.
- **Mutation helpers must refuse patterns that match twice.** `wsub` replaced the first of two identical loops, and V7 "survived" a mutant that changed the wrong one. The runner now checks every pattern for uniqueness first.
- **A pointer is a borrow nobody tracks.** Anything the borrow checker would have tied to it has to be reconstructed where trusted code runs.

## 2026-11-22: KEEL-092 std.slice verified algorithms
**Wave/slice:** W4 S4.4 · **Author:** Tom Tarpey · **PR:** KEEL-092

**What:**
- **std.slice** (std.slice(3)): `contains`, `binary_search`, `fill`, `copy_from`, `swap`, `reverse`, `insertion_sort` and `sort` (heap sort).
- **The acceptance holds:** both sorts are proven `sorted(a) && is_permutation(a, old(*a))` for any `T: Ord`. `must_pass/slice.kl` and `slice-structs.kl` prove 711 obligations at `u32`, `i64`, a struct ordered by one field, and a struct with a Drop. `must_fail/slice-soundness.kl` holds 9 traps.
- **One trusted function,** `swap`, which the compiler writes. Everything else is Keel code proven from swap's contract.
- **`Ord` gained `transitive_le`.**
- **Proving them found gaps,** in the VC, the solver bridge and inference: BUG-0045 to BUG-0050, plus the trigger fallback and std.core's visibility (architecture 07 section 25, 08 section 15).
- **Mutation testing:** 17 mutants, 15 caught, L1 equivalent. T1's survival showed that a stricter trigger policy for laws was needed only while BUG-0049 stood, so it was dropped.

**Decided with the project lead:**
- **Generic over `T: Ord`, with a new Ord law,** rather than integers only. "At most" is not transitive from the old three laws.
- **Both heap sort and insertion sort.**
- **Benchmarks deferred to KEEL-061.**
- **Contracts in the type's own `eq` and `cmp`,** with permutations counted by `==`.
- **A built-in `swap`** rather than `T: Copy` sorts.

**Why this way:**
- **The sort itself was never the hard part.** The proofs got there by small lemmas, each with its own small context, and by fixing what the prover did not know: struct values with equal fields as one value, matches that forgot their arms, definitions missing inside quantifiers.
- **Sizes:** one function of insertion sort timed out at a struct type; split into five, the slowest takes 100 ms. Heap sort is the same shape: `larger_child`, `sifted`, `settled`, `still_from`, `heap_upto`, `popped`, `kept`.
- **std.core is visible everywhere,** instead of having meaning laws. A law about each integer type's `cmp` would be proven in every program, about 80 obligations more each, while expanding std.core's bodies costs nothing.

**Learned:**
- **Profile the instantiations before guessing.** `smt.qi.profile`, with a `:qid` given to each quantifier, named the culprit every time: Eq's and Ord's transitivity, and later nothing at all, which pointed at the solver bridge.
- **Diff the query keel solves against the one it prints.** Heap sort timed out in keel and proved in 0.03 s from `--smt-out`. Dumping the API's solver (`Z3_solver_to_string`) showed weight 0 on every quantifier (BUG-0049).
- **A fact over every handle starves the model finder.** Struct extensionality as `forall h: h == mk(fields of h)` made proofs fast and must_fail's counterexamples time out. The same fact per compared pair keeps both.
- **`ghost let s = a` borrows; `ghost let s = *a` keeps the values.** The first made every "permutation of the start" invariant vacuous, and the solver hunted for a proof that did not exist.
- **Heavy suites get their own meta-tests.** must_pass/slice.kl joined num.kl apart from determinism-must_pass, and run tests now have 300 s, as proofs do.

## 2026-11-22: KEEL-091 std.num and std.mem
**Wave/slice:** W4 S4.4 · **Author:** Tom Tarpey · **PR:** KEEL-091

**What:**
- **std.num** (std.num(3)): `checked_add`/`sub`/`mul`/`div`, `saturating_add`/`sub`/`mul`, `trunc`, `pow2`, `is_pow2`, `align_up`, `leading_zeros`, `trailing_zeros` and `count_ones`. All are generic over every integer type, written in Keel, and proven per instance: 1683 obligations at all ten types, in `must_pass/num.kl` (unsigned, and the code that uses the contracts) and `must_pass/num-signed.kl`, 0 trusted lines.
- **std.mem** (std.mem(3)): `swap`, `replace`, `drop`, also in Keel with nothing trusted.
- **The `Int` bound** (keel-generics(7)): a `T: Int` allows arithmetic, comparisons, casts, `T.MIN`/`T.MAX` and literals 0..127, and is `Eq`, `Ord` and `Copy`.
- **The refill rule** (keel-ownership(7) MOVES): a value may move out of `*r` or `a[i]` when this statement or the next puts one back. It is enforced in moves, honoured by drop elaboration, and re-checked by the drop checker.
- **Laws assumed where reached** (architecture 07 section 24): an obligation assumes a law only if its goal, path or facts reach the law's functions.
- **cgen** folds `unsigned >= 0` and its relatives (09 section 15).
- **Bugs fixed:** BUG-0042, BUG-0043 and BUG-0044, all found writing std.num's contracts.
- **Not done:** `take` (needs `Default`), and `size_of`/`align_of` (need layout, W5). Wrapping arithmetic stays the `+% -% *%` operators, and min/max stay std.core's.

**Decided with the project lead:**
- **A `T: Int` bound,** not one function per type or a macro: one body, proven at each width.
- **`take` waits** for `Default`.
- **`size_of`/`align_of` wait** for layout (W5).
- **Bit counts proven by arithmetic now,** not trusted builtins waiting for `@bitvector`.

**Why this way:**
- **swap and replace need no trusted code.** Keel has no unwinding, so a place emptied by a move and filled by the next statement is never observed empty. Only a read inside the refilling statement could see it, and that is O0001. Rust needs `unsafe` for `mem::swap` because a panic between the two writes could observe the hole.
- **The law filter is sound by construction:** it only removes assumptions, which can make a proof fail but never pass wrongly. It removes real cost: once `Int` brought std.core's Ord laws for each integer type, their quantifiers made Z3 drop its nonlinear procedure, and `div_le` went from 60 ms to a timeout.
- **`checked_mul` stands on one lemma.** The overflow test `a > T.MAX / b` needs `a <= m / b ⇔ a * b <= m`, which Z3 does not find unaided at 64 bits. One lemma, applied per sign case, proves it once for every width.

**Learned:**
- **Run `-j16`, not just `-j1`.** `align_up`'s `%` proved alone and timed out under the determinism test's `-j16`. Naming the quotient and proving the multiple-of fact in a lemma made it 0.1 s under load. Every new proof suite should run at `-j16` before it is pinned.
- **Big suites need their own ktests.** num.kl alone took about as long as the rest of must_pass together under ASan, which pushed the determinism ktest past its 300 s limit when run beside the others. It is now two files with their own determinism and cache ktests. The meta-tests also run with a 10 s timeout per obligation: they compare outputs, not speed.
- **The independent drop checker paid for itself.** The first literal-index refill (`a[1]`) would have dropped the moved-out value a second time: the elaborator keyed the place after hoisting the index into a new local. The drop checker stopped it at compile time, with "drops `(*_1)[_5]`, which was dropped".
- **A literal that cannot be represented must be refused.** BUG-0044 had been latent since KEEL-022: nobody had written 2^64 in a contract before.
- **`std/` is embedded at configure time,** so a new std file needs `cmake` re-run, or the binary checks against the old std.
- **A non-`pub` law is a fact nowhere,** including its own module. A fixed fact a module needs internally is a lemma it calls.

## 2026-11-21: KEEL-074 Alloc, Box, Vec
**Wave/slice:** W4 S4.2 · **Author:** Tom Tarpey · **PR:** KEEL-074

**What:**
- **`Vec<T>`** (std.vec(3)): `new`, `with_capacity`, `len`, `push`, `pop`, `get`, `set`, `as_slice`, each with a contract over its model `v.view()`, a `seq<T>`.
- **`Box<T>`** (std.box(3)): `new`, `get`, `set`, `into_inner`, with its value as its model.
- **Allocation:** code allocates through `a: &mut A` with `A: Alloc`. `SysAlloc` is the one allocator in W4, and running out of memory is a `Result`.
- **Freeing:** both free their memory when dropped, elements first.
- **Trusted internals:** a `trusted struct` and bodyless `trusted fn`s of std, whose C the compiler writes per instance. That is 158 lines of C and 79 of contracts, against a budget of 300, counted by a test.
- **Acceptance:** client code is proven against the seq model (`must_pass/vec.kl`, 33 obligations; 8 traps in `must_fail/vec-soundness.kl`), and a program using Vec and Box runs on the whole matrix under ASan and UBSan with leaks checked (`run/vec.kl`).
- **From KEEL-071's notes:** the four move mutants waiting for a struct with a non-Copy field (M3, M12, M17, M20) are caught, by `regress/own/moves-O0001-vec.kl`.

**Decided with the project lead:**
- **Internals built into the compiler,** not in trusted Keel. `trusted fn` and raw pointers are KEEL-080's (W5), which can later move them into Keel.
- **SysAlloc now, BumpAlloc later.** The manual's BumpAlloc over a borrowed `&mut [u8]` was unsound with second-class references. A Vec does not borrow its allocator, so the buffer could go out of scope while the Vec still points into it, and nothing in the type system could see it.
- **Drop frees,** so nothing is freed by hand, twice or never.
- **`A: Alloc` as a generic bound,** monomorphized like any other.

**Why this way:**
- **A Vec *is* a seq in the VC, not a struct with a `view` field.** A struct with no fields has one value, so `v == w` would hold for any two vectors, and `view` as an uninterpreted function of a handle would make equality say nothing about elements. Mapping the type itself (`Module::models`) gives a Vec everything a seq already has: extensional equality, length facts, counterexamples printed as `[1, 2]`.
- **Contracts in Keel, C in the compiler.** The contracts are what a reviewer reads and what the prover assumes, so they live in std's source. The C is the smallest thing that meets them, and the run matrix checks it against the sanitizers.

**Learned:**
- **The manual sketch had an unsound allocator.** Rule 4 (no stored references) and an arena over a borrowed buffer cannot both hold, and no checker would have noticed: the danger is a lifetime the language does not have. Writing the contracts out found it before any code did.
- **Found on the way:** BUG-0041. A function of a generic type called through the type (`Vec.new()`, `W.mk(1)`) was never instantiated, and was rejected with T0001. It is older than this ticket; Option and Result have no such functions, so nothing had met it.
- **`as_mut_slice` and `Box.get_mut` wait.** A write through a returned `&mut` must change the Vec's model, and the prover does not yet follow a reference that a call returns.

## 2026-11-21: KEEL-073 Drop elaboration
**Wave/slice:** W4 S4.2 · **Author:** Tom Tarpey · **PR:** KEEL-073

**What:**
- **Values are dropped** (keel-ownership(7) DROP): each owned value whose type has an `impl Drop`, or contains one, is dropped exactly once, at the end of its owner's scope in reverse order, unless it moved. Its `drop` runs first, then its parts'.
- **The rules around it:**
  - temporaries are dropped at the end of their statement (before the branch, in a condition);
  - an assignment drops the old value after making the new one;
  - a moved-out field leaves the rest to be dropped;
  - a match arm that takes a part takes the whole value and drops what it ignores.
- **Drop flags** where a move depends on the path, kept field by field for structs.
- **Type rules:**
  - a type with a Drop is not Copy (`T: Copy` and `[x; n]` refuse it);
  - `impl Drop` is for structs and enums;
  - `x.drop()` is T0001;
  - moving a part out of a type with its own Drop is O0007.
- **C:** one drop function per type, flags as `bool` locals.
- **Acceptance:** the drop-exactly-once property holds. DROP-001 checked 60,000 generated programs, 83% of them accepted by the ownership pass, against an independent checker on KIR. Four run programs print each drop, on every compiler and level and under ASan.

**Decided with the project lead:**
- **Drops are decided in HIR, checked on KIR.** The backend compiles HIR, so the elaborator rewrites exec HIR after erasure, and assertion builds lower it to KIR again for an independent checker, as the aliasing validator does for borrows.
- **Rust's rules for part moves:** the parts not moved are dropped at scope end, and moving out of a type with its own `drop` is O0007.
- **No direct `.drop()`;** `std.mem.drop` comes with std.mem (KEEL-091).

**Why this way:**
- **After the proofs.** Drops do nothing a proof can see: `drop` has no contract, and it only gets `&mut` to a value that is going. So elaborating after erasure changes no obligation, and the VC never meets a `Drop` (it would report one as unsupported, not skip it).
- **The checker follows flag values, not Maybe.** The elaborator's Maybe is what makes it need a flag; the checker can only trust a flag by following both of its values. Splitting worlds is exact and, for flags this local, cheap.
- **An arm takes the whole subject.** Binding the ignored parts to hidden locals of the arm keeps the subject a single value (there or not), rather than a value with holes for each variant. The cost is that those parts are dropped at the arm's end, not the subject's. That is a difference in order only, and the manual says so.

**Learned:**
- **The independent checker earned its place at once.** It found three elaborator bugs before any test did:
  - `&mut x` treated as a move;
  - two Maybe fields merged under one flag;
  - a whole-struct flag gone stale when a field moved.
  The law found the last two and the run tests found the first; each became a fix and a mutant.
- **A checker needs tests that it rejects.** The law only shows the checker accepts good programs, so a checker that accepted everything would pass it. Unit tests feed it programs never elaborated, and programs elaborated twice.
- **Field-level state needs field-level types.** Splitting a struct's state needs each field's type, generic instances included; `hir::field_needs_drop` answers without substituting, so a const module will do.

## 2026-11-21: KEEL-126 Split `>=` and `>>=` after type arguments
**Wave/slice:** W4 S4.3 · **Author:** Tom Tarpey · **PR:** KEEL-126

**What:**
- **A `>` closing type arguments may start a longer token** (keel-syntax(7) TYPES): `>=` is `>` then `=`, `>>=` is `>` then `>=`, as `>>` was `>` then `>`. So `-> Option<u32>= None`, `-> Pair<T, T>= Pair { ... }`, `let x: Option<Option<u8>>= None` and `const C: Option<u8>= None` parse.
- **Unchanged:** `>=`, `>>` and `>>=` outside type arguments, and a `>>` or `>>=` with one level open is still P0002 at that token.
- **Acceptance:** `regress/parse/close-angle.kl` checks every form above and the operators beside them; `close-angle-errors.kl` pins the errors; `close-angle-spans.ktest` the spans.

**Why this way:**
- **Split the token in the parser, not the lexer.** The lexer cannot know a `>` closes type arguments, which depends on what the parser has open. The parser keeps the rest of the split token beside the token stream (`rest_`), so the tokens, the newline table and `--dump-tokens` are unchanged.
- **One rule for all three.** The old `pending_gt_` counter owed a `>` after `>>` but could not leave an `=`. The rest-of-token slot does both, and `>>=` is just two splits.

**Learned:**
- **A split token needs its own span arithmetic.** The type ends after its own `>`, and the rest begins there. Otherwise a type's span would stop before the `>` or overlap the body's `=`. The spans golden pins it, and PARSE-002 checks nesting.
- **`bump()` now returns a copy.** It used to return a reference into the token array, valid for ever. The rest of a split token lives in the parser and is gone after the next `bump()`. Two callers kept the reference for a line, so the change is safe today, and a copy keeps it safe.

## 2026-11-21: KEEL-028 Traits with laws
**Wave/slice:** W4 S4.3 · **Author:** Tom Tarpey · **PR:** KEEL-028

**What:**
- **Traits** (keel-generics(7) TRAITS): `trait Name { fn ...; law ... }`, with method signatures that carry contracts, and laws. `Self` names the type in a trait or an impl.
- **`impl Trait for Type`** for non-generic structs and enums, integer types and `bool`, in the module of the trait or of the type, once per pair. Each method has the trait's signature and the trait's contract.
- **Laws proven per impl** (T0020 at the impl when one may not hold), then used as facts in every proof, so generic code relies on them.
- **Bounds are traits:** `T: Shape` gives `x.area()` on a `T`. A type argument meets a user trait by its impl.
- **std.core** (new) declares `Eq`, `Ord` (with their laws) and `Drop`, and implements Eq and Ord for every integer type and `bool`. `Copy` stays structural; `Hash` and `Default` say when they come.
- **Operators:** `==`/`!=` on a type with `impl Eq` call `eq`; `<`, `<=`, `>`, `>=` with `impl Ord` compare `cmp` to `Less`/`Greater`. In contracts `==` is identity.
- **Acceptance:** Ord's laws for the u32 impl are proven (`must_pass/traits.kl`, 29 obligations), and `before<T: Ord>` at u32 uses antisymmetry to prove `!(before(a, b) && before(b, a)) || a == b`.

**Decided with the project lead:**
- **`eq` is a free method with laws,** not tied to identity: a type's equality is whatever its impl says, held to reflexive, symmetric and transitive.
- **Minimal traits:** no generic traits, default bodies, associated types or generic impls yet.
- **Eq and Ord now, Drop declared** (no impls until destructors); Hash and Default with the collections.

**Why this way:**
- **A law is proven where its impl is,** and then trusted everywhere. It is proven once per type, not once per use, and the error points at the impl that breaks it.
- **std's impls are proven lazily,** only in programs that use them, as std's generic code is. Otherwise every program would prove some sixty laws of integer types it never compares through a trait.
- **Integers keep native operators.** Their std impls agree with them, and their laws are proven, so the trait adds nothing but calls.

**Learned:**
- **A law about a pure function is only usable if calls name it.** An exec call's result was any value of its type, so `cmp(a, b) == Less` at one call said nothing about another. A pure call's result is now that function's value at those arguments, and laws are stated over the same values rather than over inlined bodies (`as_values_`).
- **An `impl`'s contract belongs to its trait.** Letting an impl strengthen `requires` would break callers that know only the trait. Letting it weaken `ensures` would break generic code. So an impl may only add `decreases`.
- **Found on the way:** BUG-0040. Two methods of the same name on different types (`Version.eq`, `Letter.eq`) had the same C name, and the C compiler refused the program. It predates traits; inherent methods had it too, but no program had two of the same name.

## 2026-11-21: KEEL-027 Generics and monomorphization
**Wave/slice:** W4 S4.3 · **Author:** Tom Tarpey · **PR:** KEEL-027

**What:**
- **Generic code of your own** (keel-generics(7)): type parameters on `fn`, `struct`, `enum` and `impl`, opened to user code from KEEL-090's std-only start.
- **Bounds** `Eq`, `Ord` and `Copy`, built in until traits (KEEL-028).
- **Type arguments** inferred from `::<...>`, the receiver, the expected type and the arguments (and struct literals' fields), or written as `f::<u32>(x)`. The lexer has a `::` token for it.
- **Monomorphization for free functions and generic ADTs:** the HIR validator, the VC and the backend read a field's type in its instance.
- **`?` on Option and Result**, lowered to the `match` it means (keel-control(7)).
- **Ownership errors in an instance** carry a note naming it.
- **`keel prove` names the generics no code uses**, which are not proved.
- **Instantiation without end** (`f<T>` calling `f<Pair<T, T>>`) is T0001 past 32 levels or 256 parts, instead of a hang.
- **Acceptance:** generic swap, max and a user `Maybe<T>` (and `Option<T>`'s `?`) check, prove (`must_pass/generics.kl`, 32 obligations) and run (`run/generics.kl`, on every compiler and level of the matrix).

**Decided with the project lead:**
- **Built-in bounds now,** so `max` works in this ticket, not after traits.
- **`f::<u32>(x)` for type arguments,** since it is never ambiguous with `a < b`.
- **Const generics are a ticket of their own** (KEEL-125, W5).

**Why this way:**
- **Ownership is checked per instance,** not on the generic body. References are allowed as type arguments (`Option<&mut u32>` already was), and the second-class rules depend on the concrete type. The cost is that an error a type causes is reported at the generic's body, so the diagnostic says which instance.
- **`Copy` is a bound** so a generic that copies a `T` can say so, and the error comes at the call instead.
- **`?` lowers to a `match` and a `return` in HIR,** with fresh locals, so ownership, the VC and the backend needed nothing new and prove it as written out.

**Learned:**
- **A generic that is never used is never proved.** That is the honest consequence of per-instance proof, and the summary line now says it rather than reporting "proved 0 obligations" for a file of generics.
- **The instance limit had to count size, not just depth:** `Pair<Pair<...>>` doubles its printed name per level, so 32 levels of names alone would not finish. The type's size is counted, memoized, before any name is printed.
- **Found on the way:**
  - BUG-0038: a `match` arm `{ return e }` in a value was an internal error. It predates this ticket and was found by writing out what `?` means.
  - A `>=` that closes type arguments is not split as `>>` is (`-> Option<u32>= None`). It is older too; filed as KEEL-126.
- **A false proof older than W4, found by the proofs lane: BUG-0039.** A definition in a branch lent its type's range to every path, so `let x = c - 48` under `c >= 48` made `c >= 48` known everywhere.
  - It surfaced because the lane mutated a contract I had just strengthened, made it false, and it still proved.
  - Fixed in `define()` and in the struct and variant constructors, and no proof in the corpus needed the leaked facts. Recorded as VC-004.
- **Mutation:** G1 to G40, of which 38 were run and 37 caught. The first run left four survivors, three of them gaps in the tests:
  - `T: Ord` used with `==`.
  - A `T: Eq` passed where `Ord` is needed.
  - The BUG-0038 fix itself: `?` builds its `never` block directly, so it never reached the checker's block typing.
  - The fourth, G34 (lowering goes on after its own error), is equivalent: the passes after it need clean input. G32 and G33, the limit off, are not run, since their test would never end.
- **TC-002 caught a double report** in the first version of `<` on a `T`: the left side was inferred twice, so a mistake inside it was reported twice.

## 2026-11-21: KEEL-075 Independent ownership validator
**Wave/slice:** W4 S4.1 · **Author:** Tom Tarpey · **PR:** KEEL-075

**What:**
- **The validator:** `check_aliasing` (`own/src/aliasing.cpp`) re-checks O0002 to O0004 on KIR. It is written apart from `borrows.cpp` and computed differently (architecture 06 section 10): what each local holds is flow-sensitive, and whether a local is still used is a forward search from each access.
- **Where it runs:** in assertion builds (dev and sanitizer presets: every test in debug CI), after the checkers, when they reported nothing. A finding is an internal compiler error.
- **The law, ALIAS-001:** on a generator of borrow-heavy programs (rebinding, reborrows, calls that lend or take values, indexes, whole structs, a moving `Option<&mut>`, `if` on a borrowed `bool`), what the checker accepts the validator accepts.
- **Zero disagreements:** on the corpus (656 tests), and on 60,000 generated programs after the fix below.

**Why this way:**
- **The law only constrains one direction.** The validator's live loans are a subset of the checker's, so a correct checker can never be contradicted. So it can be simple without false alarms, and anything it does report is a checker bug.
- **The validator had to be more precise**, not just different: the same model written twice would share its blind spots.
- **Its teeth, two ways:**
  - Alone, without the checker, it finds every trap in the O0002 to O0004 corpus (unit test).
  - Mutants that make the checker unsound are caught by ALIAS-001 alone, the trap files not run: B1 to B17, with 17 of 17 caught at CI's 10,000 cases. B5 (no liveness from an `else`) once slipped through the runner's 3,000, but falls within 2,500 on every seed tried.
  - Mutants that weaken the validator are caught by its unit and driver tests: V1 to V23, with 20 caught. V8 and V10 were equivalent, so their code was deleted. V14 (the return reads the result) is equivalent until drops put statements before the return (KEEL-073).
- **Testing the wiring:** `make_own_pass(false)` (tests only, like `make_erase_pass`) runs the pass without the checker, so a trap reaches the validator and the ICE path.

**Learned:**
- **The validator found a checker bug on its first large run,** after 9,076 generated programs: BUG-0037. Passing a `&mut` while `&*r` was live was a "read" of `r`, so the shared reborrow allowed it, and the prover then proved a stale value. The corpus never had a shared reborrow of a `&mut` that was then passed on.
- **The first generator only reached some rules:** mutation of the checker showed five rules it never exercised. Those were reborrows, indexes, whole-struct accesses, a borrowed `bool` as a condition, and moves of owned values. The generator now writes all of them.

## 2026-11-20: KEEL-042 &mut in proofs
**Wave/slice:** W4 S4.1 · **Author:** Tom Tarpey · **PR:** KEEL-042

**What:**
- **Already there from W3:** `old(*p)`, the call rule for direct `&mut` arguments, and field-level `&mut s.f` (KEEL-040, KEEL-057). swap and inc proved before this ticket, and still do (`must_pass/references.kl`).
- **New:** writes through any reference variable (architecture 07 §20). A `let r = &mut p` whose place the prover can name writes `p` back, its indexes as at the borrow. One it cannot name, from a call or a payload, makes what it may point into unknown.
- **The manual** (keel-contracts(7) VERIFICATION) says exactly what a write through a reference, a `&mut` inside an argument, and a loop make unknown.

**Why this way:**
- **Exactness comes from the borrow checker,** not from the prover: while `r` lends `p`, nothing else touches `p`, so a write through `r` can be replayed onto `p` at once. No separate heap model or permission logic is needed.
- **Indexes frozen at the borrow:** `&mut a[i]` then `i = 0` still writes `a[1]`. That is what the C does, and the checker allows changing `i`.

**Mutation:** R1 to R22, with 20 caught. Seven of those needed new tests: the rebinding cases, a target lost at a join, `&mut &mut`, a call in an index, and a `&mut` met through a `match` binding. R11 and R12 are equivalent today (ledger REF-001), and are kept as defence.

**Learned:**
- **Two false proofs found writing the soundness tests,** both older than this ticket:
  - BUG-0035: a `&mut` inside an argument (`Some(&mut v)`) did not make the caller forget `v`.
  - BUG-0036: a loop did not forget what a `&mut` call in its body changed.
  Both followed from "what may change" being computed from the shapes of assignments and arguments rather than from types. It is now one function, `roots`, used by both rules.
- **The first `roots` was too eager:** it followed every value, so `let best = a[0]` made the loop that changed `best` forget `a`'s length too (`must_pass/arrays.kl`). Only a type with a `&mut` can change what it points at.

## 2026-11-20: KEEL-072 Borrow checking with second-class references
**Wave/slice:** W4 S4.1 · **Author:** Tom Tarpey · **PR:** KEEL-072

**What:**
- **Manual first:** keel-ownership(7) BORROWS gives:
  - how long a loan lasts and what carries it;
  - the table of what a `&` and a `&mut` loan allow;
  - calls and left-to-right arguments;
  - what "second-class" means and where such types may not go;
  - exactly what a second-class result may borrow.
  keel-errors(7) O0002 to O0006 are precise.
- **The checker** (architecture 06 §9): loans and what carries them, liveness of locals, conflict checks on overlapping places, O0005 on declarations and arrays, and O0006 on results. It runs in `keel check` after the move analysis.
- **The corpus:** `regress/own/` has 75 traps and 49 must-pass functions, over the W4 gate's 100 (`regress/own/count.ktest`). Every existing program passes the checker unchanged.

**Why this way:**
- **Liveness of locals, not of regions.** Rule 4 keeps references out of data, and rule 5 fixes where a returned one comes from, so a loan can only live on in locals. Backward liveness of locals, plus who carries what, is the whole analysis. No lifetimes, no regions.
- **Each loan's first conflict only:** a `match` under a `&mut` touches the subject three times, and one report is the mistake.
- **Fields and payloads keep the span of their type,** so O0005 points at the type as written, not at the struct.

**Learned:**
- **Rust's two-phase borrows have a cost here.** Without them, `f(&mut a, a.len)` is an error. The manual says so and shows the fix rather than carrying the special case.
- **A skip that hid a real conflict:** the checker ignored a loan at its own statement, so a loan kept from the previous iteration of a loop met the next one unseen. Mutation testing showed the skip did nothing a test checked, and a test showed what it hid. It is gone, and so is a second skip that was dead code.
- **Mutation testing: 26 mutants, 25 caught, one equivalent** (`_0` read at a return: only storage statements come after its assignment), once five cases were added.

## 2026-11-20: KEEL-071 Init and move analysis
**Wave/slice:** W4 S4.1 · **Author:** Tom Tarpey · **PR:** KEEL-071

**What:**
- **The project lead's call: Copy is structural.** A type is Copy when every part is plain data: no `&mut`, and nothing that owns memory (Box and Vec, KEEL-074). This was chosen over the manual's opt-in `@copy`, which could not parse before W5 and would have broken the W3 corpus. keel-types(7) COPY AND MOVE now says so.
- **Manual first:** keel-ownership(7) gains MOVES: what moves, what only looks, that a direct `&mut` argument is lent again, and O0007. keel-errors(7) gains O0007 (move out of a reference or an element), and O0001's text is exact.
- **The pass** (architecture 06 §8): `keel check` now runs `Stage::Own` after lowering: KIR, its validator, then a forward "may have moved" dataflow over move paths. It reports O0001 with the move site, and O0007.
- **Initialization needs no analysis:** every `let` has a value (P0002 otherwise), so "init" in the ticket's name is only the re-initialization of a moved variable by assignment.
- **No existing program moves wrongly:** every test passes unchanged.

**Why this way:**
- **Paths cut at a deref or an index,** with a move past one an error (O0007). So no path ever names memory behind a reference, and the borrow checker (KEEL-072) can reason about locals alone.
- **Report on a final pass after the fixpoint,** so each problem is reported once, however many iterations a loop needs.

**Learned:**
- **BUG-0034:** a payload that is a reference was matched as what it points at: `Some(_)` on `Option<&mut u32>` was an internal error, and `Some(x)` on `Option<&u32>` bound a `u32`. Found by the first tests with second-class payloads.
- **Mutation testing: 24 mutants, 17 caught.**
  - Three are equivalent: storage clears what the following assignment clears anyway; index locals are Copy; nothing past a deref is ever moved.
  - Four need a struct with a non-Copy field, which only Box or Vec can give (a `&mut` field is O0005). KEEL-074's notes carry them.

## 2026-11-20: KEEL-070 KIR lowering
**Wave/slice:** W4 S4.1 · **Author:** Tom Tarpey · **PR:** KEEL-070

**What:**
- **Manual first:** keel-check(1) documents `--dump-kir`. keel-ownership(7) gains PLACES: fields are separate places, the elements of an array are one, and ghost and spec code are never checked.
- **KIR** (architecture 06 §7):
  - `keel_own` lowers each exec function to locals and basic blocks of places, rvalues, calls and storage statements, with goto, branch, return and unreachable terminators.
  - Each projection records its type.
  - Every exit from a scope ends its locals' storage.
  - The blocks no jump reaches are dropped.
- **The validator** checks structure, place typing, and that storage balances on every path. `--dump-kir` runs it, and a problem is an internal error.
- **Acceptance:** all 93 programs of the examples and the corpora that check lower to valid KIR (`regress/kir/all.ktest`); KIR-001 holds over generated programs.

**Why this way:**
- **No move or copy in lowering.** An operand is a read of a place; KEEL-071 decides from the type whether it moves. So the Copy rule lives in one place.
- **Storage on every exit, checked now.** Drop elaboration (KEEL-073) needs to know which locals end on each path. A validator rule today is cheaper than a wrong drop later.
- **Dead blocks dropped:** code after a `return` never runs, so the checker should not report it.

**Learned:**
- **`?` had fallen between two tickets.** KEEL-026 left it to KEEL-090, which did not do it, and V0011 still said "`?` is proved from W3". It is KEEL-027's now, and the message says so.
- **Mutation testing: 22 mutants, all caught** once two tests were added: a variant with two payloads bound, and a join reached with different locals live.

## 2026-11-19: W3 exit: Data and Laws
**Wave/slice:** W3 · **Author:** Tom Tarpey · **PR:** W3 exit

**What:** all 11 W3 tickets are Done (KEEL-017, 018, 026, 040, 041, 096, 025, 090, 057, 059, 060). The exit gate (PRD §W3):
- **Ring buffer with struct invariant and laws verified.** `keel prove examples/ring.kl` proves all 26 obligations, its test block included (`proofs/examples.ktest`), and `keel test examples/ring.kl` runs it (`run/ring-test.ktest`).
- **Multi-module packages build.** `examples/stats` (three modules) proves, builds and runs (`regress/modules/example.ktest`).
- **std.core, std.option and std.result verified,** within the project lead's scope for KEEL-090. Option's and Result's methods are written in Keel with exact contracts, proven, 0 trusted lines. std.core's W3 part is its constants and the built-in `min`/`max`; its traits and `T: Ord` are W4 (KEEL-027, KEEL-028), as std.core(3) says.
- **`keel test` runs test blocks** (TEST-001).
- **Checks:**
  - `KEEL_IMPLEMENTED_WAVE` is 3, so all 25 tagged manual examples up to W3 run (`ctest -L manual`).
  - No ledger row naming W3 is still Stated.
  - Every law at 100k cases: 44 laws in 9 binaries, none falsified (smt 880 s).
  - Mutation testing: 99.8% (447 of 448 scored; 49 equivalent).
  - All four presets: 629 tests each, on dev, release, asan-ubsan and clang.
  - The site, links, diagrams and format.

**Why this way:** the std.core gate item is met as the scope decision drew it, not stretched. Proving trait-bounded `min`/`max` needs traits, and a half version in W3 would have been redone in W4.

**Learned:**
- **Load matters to proofs:** wall-clock timeouts made one proof flaky under `-j16` on two cores (Q-17).
- **Random command lines found a real bug** (BUG-0033), and the hand-written suites did not.
- **What the wave left open:**
  - Q-16 (`match` joins drop arm facts);
  - Q-17 (deterministic solver limits);
  - KEEL-080 carries `--paranoid`'s trusted-code acceptance;
  - two inference limits for W4's generics (a literal argument's type from the expected result, and variants on both sides of `==`).

**Next:** W4 Ownership and Generics.

## 2026-11-19: KEEL-060 keel test blocks
**Wave/slice:** W3 S3.4 · **Author:** Tom Tarpey · **PR:** KEEL-060

**What:**
- **Manual first:** keel-test(1) now says:
  - what is tested (a file, or every module of a package);
  - how the target and filter words are told apart;
  - how a test is proven (`expect` is assumed after it, never an obligation);
  - how tests run (each stops at its first failure, the next one still runs);
  - the exact `ok`/`FAILED` and summary lines, and the exit status.
  keel-functions(7) says what `expect` is.
- **Proof** (architecture 07 §19): a test block lowers to an exec function with a `test_name` and is proven like one, so `keel prove examples/ring.kl` now proves all 26 obligations.
- **Build** (architecture 09 §12): erasure keeps tests only for `keel test`. The backend then emits a harness of the tests the filter keeps, and `expect` becomes a check with its location.
- **Runtime:** `keel_test_main` runs each test under `setjmp`. A failed `expect`, a panic and a `--paranoid` trap `longjmp` back to it while a test runs.
- **The driver:** `keel test [file.kl | package-dir] [filter]`, with `--release` and `--paranoid`.
- **Acceptance:** `keel test examples/ring.kl` proves, runs, and prints `ok push then pop returns the same value` and `1 test: 1 passed, 0 failed` (`run/ring-test.ktest`).

**Why this way:**
- **One process, `setjmp` per test,** rather than a process per test: one build and one run, and a W3 program has no globals a failed test could leave behind. The runtime's one global is the current test's jump buffer.
- **The driver filters, not the program:** the harness lists only the tests that run, and is told how many were filtered out.
- **`expect` assumed afterwards:** a false `expect` stops its test, so the proof of what follows may rely on it, which is what lets a test index with a value it has just checked.

**Learned:**
- **BUG-0033,** found by DRV-001's random command lines. An earlier case had made a package named `test`, whose `main` mangled to the new `keel_test_main`. The class was older: a package `std` with `fn io_print` was `keel_std_io_print`. A package named after a runtime name's first word now gets a `_`.
- **keel passes a program's stdout on and leaves its stderr alone,** so a test that merges them sees an order that depends on timing; `run/keel-test.ktest` reads them apart.
- **A crashed mutation runner left a mutant's binary behind** (KEEL-059's P2: the source was restored, the build was not), and the next test run showed a ring that subtracted by adding. Rebuild after every mutation run.

## 2026-11-19: KEEL-059 --paranoid build mode
**Wave/slice:** W3 S3.4 · **Author:** Tom Tarpey · **PR:** KEEL-059

**What:**
- **Manual first:** keel-build(1) PARANOID says what is checked (V0003, V0004, V0009, V0010, V0015, and the asserts C computes exactly), the message (`panic: <what> at <file>:<line>:<col>`) and the exit status (101). keel-run(1) takes the flag, and keel-errors(7) V0008 no longer says an assert is never a run-time check. Q-03 is resolved: trap, never saturate.
- **The backend** (architecture 09 §11): each check is a statement right before the operation it guards. Overflow goes through `__builtin_*_overflow`, a narrowing cast through only the comparisons that can fail, and indexing and slicing through their bounds; `keel_trap` is new in the runtime.
- **Erasure** keeps an `assert` under `--paranoid` when C computes it exactly as the proof reads it (`erase::runnable`), as exec code.
- **Tests:**
  - The run matrix builds every run-corpus program with `--paranoid` too, plain and sanitized, and requires the same output: the ticket's "same output on valid programs", over the whole corpus.
  - `run/paranoid.ktest` gives each check a program that breaks it.
  - `regress/cgen/checked.ktest` is the golden of `keel build --paranoid`'s C.

**Why this way:**
- **Asserts that C computes exactly, only.** An assert's arithmetic is mathematical, its indexing unchecked, and it may call spec functions. Compiling `assert x + 1 > 100` in machine arithmetic would trap on values the proof says are fine, so such asserts stay proofs.
- **The builtins, not hand-written range tests.** They give the exact answer for every width, in one place, and both supported compilers have them.

**Learned:**
- **The ticket's acceptance cannot be met in W3 as written.** "Trap on deliberately-unsound trusted code" needs `trusted fn`, which is W5 (KEEL-080). The trap tests use unproven programs through cgendump instead, and KEEL-080 carries the original acceptance, with `keel build --paranoid` on a false `trusted` contract.
- **An index is always a `usize`,** so a planned shortcut (no check for a `u8` index into 256 elements) could never apply. A unit test found that, and the shortcut is gone.
- **Mutation testing: 25 mutants, 24 caught** after adding a low-side cast trap, struct `==` and a ghost local in the erase test, residue on un-erased HIR, and the golden (nothing else showed that `keel` passes the flag on). P21, a kept assert forced to exec mode, is equivalent: in W3 every statement of an exec function is exec.

## 2026-11-19: KEEL-057 C backend: structs, enums, match
**Wave/slice:** W3 S3.4 · **Author:** Tom Tarpey · **PR:** KEEL-057

**What:**
- **Types** (architecture 09 §10): a struct is a C struct of its fields. An enum is a `uint32_t` tag and a union of one payload struct per variant, one typedef per instance (`Option<u32>`: `keel_<pkg>_Option_u32`). All are passed and returned by value. Field and variant names C reserves get a `_`.
- **Expressions:** struct literals and variants are compound literals with designated members, fields are lvalues, and enum `==` goes through one `static inline` function per instance.
- **`match`** is an if-chain on a copy of the subject, with bindings, guards and a `goto` to the end, and `keel_unreachable()` after the last arm.
- **The prover, `&mut s.f`** (architecture 07 §18): the callee's value is written back to that field, keeping the others, after its `ensures` are assumed, and the invariant is proven again. Before, all of `s` became unknown, so `bump(&mut s.to)` could not be used. Sound before and after; `&mut a[i]` still forgets `a`.
- **Acceptance:** `tests/run/ring.kl`, the ring of `examples/ring.kl` driven by a `main`, proves and runs through the whole C matrix. `examples/ring.kl` itself has no `main`: its `test` block runs with KEEL-060.

**Why this way:**
- **An if-chain, not `switch`:** arms have guards and nested patterns, and two arms may test one tag. **`goto`, not `do { break; } while (0)`:** a Keel `break` in an arm must reach the loop around the `match`.
- **`uint32_t` tags** rather than section 3's `uint8_t`: no limit on variants, and the layout is no ABI until `@repr` (W5).

**Learned:**
- **Two inference limits** showed up writing `run/data.kl`: a literal argument does not take its type from the expected result (`let r: Result<u32, u8> = n.ok_or(3)` infers `i32`), and in `Some(Some(9)) == Some(o)` the left side decides. Both are for W4's generics (KEEL-027).
- **Clang's `-Wparentheses-equality`** caught a doubled pair around a one-field struct pattern; the matrix's `-Werror` is what found it.
- **Mutation testing: 24 mutants, 23 caught** once four inputs were added to `run/data.kl` (a literal inside a variant pattern, values below a range and on its inclusive end, a 64-bit refinement). C2 (a refinement's C type) is equivalent: lowering strips refinements from every type compiled code sees, fields included.

## 2026-11-19: KEEL-090 std.core, std.option, std.result
**Wave/slice:** W3 S3.3 · **Author:** Tom Tarpey · **PR:** KEEL-090

**What:**
- **Scope (project lead's call):** generics for the prelude only. W3 has just enough to write `impl<T> Option<T>`, `impl<T, E> Result<T, E>` and `ok_or<E>` in Keel. Traits, bounds (`T: Ord`), Ordering's methods and `min`/`max` move to W4 with generics and traits (KEEL-027, KEEL-028); std.core(3) and keel-generics(7) say so.
- **Manual first:** std.option(3) and std.result(3) give every method with its contract; std.core(3) and keel-generics(7) mark what is W3 and what W4.
- **Generics** (architecture 05 §7c): type parameters on `impl` and `fn`, std modules only (T0001 elsewhere). The checker infers type arguments from the receiver and the arguments. Lowering monomorphizes: one instance per type-argument list (architecture 07 §17), proven and compiled like any function.
- **std in Keel:** `std/option.kl` (is_some, is_none, unwrap_or, unwrap, ok_or) and `std/result.kl` (is_ok, is_err, unwrap, unwrap_or, ok), every contract exact and proven, 0 trusted lines. The prelude loads both into every program (architecture 10 §11).
- **`&&` and `||`** keep what their right side learned, under the left side, as the `if` join does since KEEL-096.
- **`==` with a variant on one side** takes the other side's type, so `Ok(result) == self` infers `E`.

**Why this way:**
- **Monomorphization, not polymorphic VCs.** An instance is a plain function, so the VC, the counterexample printer and the C backend needed nothing new, and a generic body is proven at each type it is used at. Polymorphic proofs come with traits, where a bound's laws are the facts.
- **std only.** A user's generic code needs bounds to be useful, and bounds are W4; letting it in now would freeze a half design.

**Learned:**
- **`a && f(x)` dropped `f`'s `ensures`** after the expression, the same gap as the `if` join. `Some(x).is_some() && b.is_none()` exposed it; must_fail/prelude.kl traps the unconditional version.
- **Adding std units broke the `--dump-ast` golden:** the dump now prints the root file only.
- **Proof timeouts are wall-clock,** so ctest at `-j16` on this 2-core machine timed out `odd_squares.kl`'s 230 ms nonlinear query (and the cache and replay suites that re-run it). At `-j3` it is green. Q-17 asks whether to move to Z3's deterministic resource limit.
- **Mutation testing: 15 mutants, 14 caught.** G15 (the "type argument cannot be inferred" T0001) cannot be reached in W3: every std generic's parameters appear in `self` or an argument. It becomes testable with W4's user generics.

## 2026-11-19: KEEL-096 std.spec: seq, set, map lemma library
**Wave/slice:** W3 S3.2 · **Author:** Tom Tarpey · **PR:** KEEL-096

**What:**
- **Manual first:**
  - std.spec(3) lists every operation of `seq`, `set` and `map` with its type and meaning, extensional equality, and the spec functions and lemmas.
  - Two lemmas changed shape: `sum` takes index bounds, and `perm_trans` is over `seq<int>` until generic functions arrive (W4).
  - keel-types(7) points there.
  - keel-spec(7)'s `reverse_twice` example claimed fuel proves a law about every sequence, which no fuel does. It is now `tri(3) == 6`, with a note that induction needs a lemma.
- **The types:** `TypeKind::Seq`, `Set` and `Map`, with each operation typed and lowered to an `ExprKind::SpecOp` node (architecture 05 §7b). In specs a `seq<u8>` is a `seq<int>`. The type functions are spec-only (T0010).
- **The encoding** (architecture 07 §16):
  - sequences reuse arrays' `%len` and `%at`;
  - a sequence built in a spec is a function term of its operands;
  - sets and maps are membership, size, keys and values functions;
  - equality is extensional.
- **std in Keel:** `std/*.kl` is embedded in keel and loaded when imported (architecture 10 §10). `std/spec.kl` has `sorted`, `sum`, `count`, `is_permutation`, and the three lemmas, `sum_split` by induction. The parser accepts the keyword `spec` as a `use` path segment.
- **The `if` join** keeps what a branch learned, under its condition. `sum_split`'s induction step needed it.
- **Acceptance:** the lemmas are proven (STD-001). "Used by std.slice" waits for std.slice itself, KEEL-092 in W4.

**Why this way:**
- **Terms, not fresh handles, for built sequences.** `sorted_sub`'s `ensures sorted(a[i..j])` and its caller's `assert sorted(a[0..2])` named two fresh slices with equal elements. An uninterpreted `sorted` of the two is unrelated without extensionality, which the solver does not do. As terms they are one value. Arrays in compiled code keep fresh handles: their writes are in place, and nothing changed there.
- **Index bounds for `sum`.** A recursive spec fn over slices makes a new sequence at every level, which needs extensionality again.

**Learned:**
- **A failed assert is assumed after it,** so the first must_fail draft, with all its traps in one function, proved seven of them vacuously. One trap per function.
- **A lemma call with a spec argument (`sum_split(seq.of(a), ...)`) was lowered as compiled code:** an internal error, latent since lemmas were lowered (KEEL-032), since no argument could be spec before seqs. Any call that is not exec is a ghost statement now.
- **Mutation testing: 26 mutants, all caught**, after two traps were added: an empty map's keys, and a sequence equal to a longer one.

## 2026-11-19: KEEL-025 Modules: use, pub, multi-file, prelude
**Wave/slice:** W3 S3.1 · **Author:** Tom Tarpey · **PR:** KEEL-025

**What:**
- **Manual first:** keel-modules(7) says what a module is (a file under `src/`, named by its path), what `use m` and `use m.{x}` do, what is private (items, fields, methods), how cycles are reported, and how proofs see other modules (PROOFS ACROSS MODULES). keel-spec(7) and keel-errors(7) N0003, N0004 follow.
- **The driver** finds every module and lexes and parses each one. Later passes see one program module whose items are all the modules' (architecture 10 §9).
- **The resolver** resolves a package in four phases: declare, imports, cycles, bodies (architecture 04 §7).
  - `use m.{x}` binds the item's own `DefId`.
  - Nothing is re-exported.
  - A private item is N0003 at the name, with where it is defined.
  - A cycle is N0004 once, at the `use` that closes it.
  - The parser gained `use a.b.{x, y}`.
- **The checker** types `geom.area`, `geom.Pt { }`, `geom.Pt.origin()` and `geom.Shape.Circle`, and reports N0003 for private fields, methods and type functions.
- **The prover:**
  - Another module's spec fn body is hidden unless revealed; a pure fn is transparent only in its own module.
  - Each `pub` law of a directly imported module is a fact.
  - Names in the logic are qualified by module.
- **C:** functions are mangled with their module; only the root's `main` is the program's.
- **Prelude:** the resolver's universe already injected Option, Result and Ordering. std's own modules come with KEEL-090, and until then a std import, whole or by name, is opaque.
- **The acceptance:** `examples/stats` (three modules) proves, builds and runs. KEEL-041's last criterion, an unrevealed body invisible across modules, is `regress/modules/proofs.ktest`, so that ticket closes too.
- **Law RES-003:** resolution does not depend on the order of the modules.

**Why this way:**
- **One program after resolution.** Modules matter for names and privacy, which the resolver decides. The checker, lowering and the prover already key everything by `DefId`, so one program module let them run unchanged: no per-module type tables, no interface files. Modules compiled separately (with interface summaries) is a W6 performance question, not a W3 one.
- **Law facts over handles, not shapes.** KEEL-041 split quantifier binders into shapes so an `exists` finds its witness. But a fact stated over constructor terms (`dist(mk(x, y))`) never matched a program's own values (`dist(q)`), and the importer timed out. A `forall`, or a law used as a fact, is now over one handle with its type's facts and invariant. Only `exists` splits.

**Learned:**
- **A dangling `std::filesystem::path`.** `for (seg : p.lexically_relative(src).replace_extension())` iterates a reference into a temporary that has already died. No module was found, with no error. It is a named local now.
- **Facts must not prove.** A law whose rule calls a spec fn with a `requires` made each importer re-prove that `requires` without the law's parameter facts: a false V0001, reported at the law's own line in another module. Evaluating a fact is now quiet. `regress/modules/ok.ktest` pins it.
- **Mutation testing: 24 mutants, all caught, after 5 survivors.** Each survivor showed a test that could not fail:
  - the re-export rule depended on module order;
  - asserts that were true either way, which a contradiction (two `double`s merged) also proves;
  - a function without an obligation, so no query declared both `Box` field functions.
- **The manual examples gate (BUG-0032) earned its keep at once.** `parse_u32.kl` and a W1 unit test assumed that unknown imports were silently opaque; they are now N0001 unless they are `std`.

## 2026-11-19: KEEL-041 spec fn, laws, lemmas, ghost code, opacity
**Wave/slice:** W3 S3.2 · **Author:** Tom Tarpey · **PR:** KEEL-041

**What:**
- **Manual first:**
  - keel-spec(7) defines unfolding and fuel (every call is a value of one function), what a law's parameters range over, what a `by` block is, and the transparency of pure functions.
  - keel-contracts(7) VERIFICATION and the keel-proving(7) checklist follow.
- **Spec fns** (Q-15 resolved): one uninterpreted function per spec fn, and at each call an equation with its body at the arguments, guarded by its `requires`. Call sites meet, so `count.kl`, `digits.kl` and `nested_loops.kl` prove exact specs.
- **Fuel:** `reveal f with fuel n` sets the unfolding depth for the whole function, lemma or law.
- **Laws** lower to ghost functions whose rule is proven as V0013. `examples/door.kl` proves, and the ring has three laws.
- **Transparent pure functions:** a pure `=`-body fn means its body in specs; its own proof covers that body's safety.
- **Quantifiers over structs and enums** split into the type's shapes. A value built inside a quantifier is a constructor function.
- **Front end:** a lemma call may end a block, and a slice is borrowed implicitly in specs. Both were needed by keel-spec(7)'s own examples.
- **The manual's examples run** (`KEEL_IMPLEMENTED_WAVE` 2), with hidden `test-context` blocks for fragments (BUG-0032).

**Why this way:**
- **Equations, not inline bodies.** The other option for Q-15 kept fuel-1 inline expansion, under which a loop over a prefix can never relate step i to step i + 1. An uninterpreted function is the standard encoding (Dafny, Verus), and the guard keeps a definition consistent outside its `requires`.
- **Shapes, not handles, for binders.** An `Int` handle binder ranges over integers, not over the type's values: nothing makes a `Pull` exist. Splitting into variants makes `exists` over a small enum quantifier-free, and is exactly as strong as "a value is its parts" (KEEL-040).
- **Laws in-module only, for now.** "A proven law is a fact for importers" and "an unrevealed body is invisible across modules" need the prover to see more than one module. That is KEEL-025's module graph, so it is done next, and closes this ticket's last criterion.

**Learned:**
- **The manual's examples had not run since W1.** Raising the gate found a W2 example that did not type-check, and a W3 example the prover showed overflows (`Circle(2479700525)`). See BUG-0032.
- **Pattern triggers must be pattern terms.** An unfolded transparent body put an `if` inside an application, the automatic trigger chose it, and Z3 rejected the query. `matchable()` now filters candidates.
- **The guard's evaluation made obligations.** Evaluating a callee's `requires` for the equation's guard re-checked the spec calls inside it: two extra obligations in `spec.kl`, found by the replay count pin. The guard is now evaluated quietly.
- **Rerun the proofs lane after adding corpus code.** KEEL-040's tests added after its lane run left 19 untriaged survivors. Most showed weak specs (now exact), the rest are equivalent. The lane is at 99.8%.
- **Mutation testing: 26 mutants, 25 caught, 1 equivalent** (F9: what a transparent body proves follows from the path). The first run left 5 survivors. Each needed a test that did not exist:
  - a spec fn whose termination check passes vacuously, whose unguarded equation would be a contradiction (`must_fail/spec-soundness.kl`);
  - a payload read of a value built in a quantifier;
  - a trigger candidate with an `if`;
  - a spec call inside a spec fn's `requires`;
  - fuel, after a fix to the runner itself.

## 2026-11-19: KEEL-040 Datatype encoding and invariants
**Wave/slice:** W3 S3.2 · **Author:** Tom Tarpey · **PR:** KEEL-040

**What:**
- **Manual first:** keel-contracts(7) VERIFICATION says how structs, enums, `match`, writes through `&mut` parameters, struct invariants and refinements are proven, and where an invariant may be broken. keel-types(7) and keel-errors(7) V0012 follow. keel-proving(7) lists them under W3.
- **Lowering:** each struct invariant and `where` clause becomes a `hir::Predicate` over a `self` local. Fields, locals, parameters and returns remember their refinement.
- **The encoding** (verification §14): struct and enum values are `Int` handles. Fields, the variant number and payloads are uninterpreted functions named after the type's instance. Equality is field by field. `match` is an `if` chain whose arms know their pattern, their guard and that earlier arms did not match.
- **Writes through `&mut` parameters** (`self.head = 0`) rebind the parameter; writes through other references stay V0011 (KEEL-042).
- **V0012:**
  - Invariants and refinements are proven where a value flows in (literal, field assignment, `let`, assignment, argument, return).
  - They are assumed where a value comes from (parameter, call result, `&mut` argument after a call, field read).
  - A `&mut self` method may break its own struct's invariant until it returns.
- **Counterexamples** show `P { x: 0, y: 1 }` and `C(3, true)`, not handle numbers.
- **The acceptance:** `examples/ring.kl` proves except its test block (KEEL-060), and `examples/bitmap_alloc.kl` proves (`tests/proofs/examples.ktest`).
- **Tests:**
  - must_pass: structs, methods, enums, refinements.
  - must_fail: struct-invariants (6 places), refinements (6 places), datatypes-soundness (6 traps).
  - V0012's must_fail lost its XFAIL.
  - A counterexample golden.

**Why this way:**
- **Handles, not SMT datatypes.** Datatypes would need a new sort kind through the logic IR, printer, normalizer, evaluator and both solver paths. Handles reuse KEEL-037's machinery, and field-by-field equality gives the one property of datatypes the prover needs. The ticket's "testers and selectors" are the tag and payload functions.
- **Assumptions on the path, not in the facts.** A value being built has proven nothing yet; a global fact would let it prove its own invariant.
- **Only `self` gets the window.** Any `&mut` parameter could in principle break an invariant temporarily. But then every write through one would need the return-time check alone, and a method is where the manual promises the window.

**Learned:**
- **`old()` dropped pattern variables.** `examples/bitmap_alloc.kl`'s `ensures match result { Some(f) => !old(self.used[f]) ... }` failed: `old` evaluated in the entry state, where `f` did not exist. The obvious fix, letting every local not in the entry state keep its value, proved `invariant i == old(i)` for a loop counter. Pattern variables are now bound variables while their arm is proven, like a quantifier's.
- **Mutation testing: 38 mutants of the encoding, 36 caught, 2 equivalent.** The first run had 12 survivors, all but two missing tests: literal and range patterns, a guard and the pattern known inside an arm, struct patterns, a match whose arms all return, invariants assumed after a call, and the rule that only `self` may break an invariant. One more showed that a literal checked only where it was returned hid the literal's own check. The proofs lane (mutating the corpus's programs) stays at 98.1%.
- **Pins move with the corpus.** Seven corpus files and one input changed nine pinned counts (cache, determinism, smt-replay). The mutation runner's baseline gate caught the two it had missed before any mutant ran.

## 2026-11-19: KEEL-026 Types: structs, enums, match, refinements
**Wave/slice:** W3 S3.1 · **Author:** Tom Tarpey · **PR:** KEEL-026

**What:**
- **Manual first:** keel-types(7) STRUCTS, ENUMS and REFINEMENT TYPES now state their typing rules. keel-control(7) MATCH gains a table of patterns and the exhaustiveness rule. keel-functions(7) METHODS and keel-errors(7) T0004 to T0006 are brought in line, and W0004 (unreachable arm) is new.
- **New types:** `Adt` (a struct or enum with its type arguments: only the prelude's Option and Result take any), `Refined`, and `Param` for generic payloads, with `substitute` and `strip_refinements`.
- **The checker:**
  - Three passes: declare every ADT, then signatures and methods, then bodies. A type that holds itself is T0001.
  - Struct literals, fields through references, methods and `Type.fn()`.
  - Variants bare or named, with type arguments taken from context.
  - `==` in executable code refused on structs.
  - Every assignable place judged.
- **`match`:** patterns are typed and turned into exhaustiveness patterns. Exhaustiveness and reachability are usefulness over a pattern matrix (`exhaust.cpp`). T0005 names a missing value (`Read(0)`, `Pair { a: false, b: false }`).
- **The HIR:** `StructLit`, `Field`, `Variant` and `Match` nodes with patterns, method calls with the receiver borrowed as asked, and `Module::adts`. The validator, dumper and eraser know them all.
- **Proving them is KEEL-040's job:** the VC and the backend report them (V0011, "emitted from KEEL-057"), and functions using refinements are deferred, so nothing is skipped.
- **The acceptance:** `examples/ring.kl` type-checks.

**Why this way:**
- **Exhaustiveness on its own, over abstract spaces.** The algorithm has a dozen subtle edges (integer boundaries, uninhabited constructors, infinite types). Separating it from AST and types let two laws compare it with brute force on generated cases.
- **Refinements stripped from values, kept on declarations.** The checker treats `Port` as `u16` everywhere a value flows, which is what the manual says. The declaration keeps the predicate for the prover. Stripping in one place (`record` and `check`) beat teaching every operator about refinements.
- **Deferred, not dropped.** Until KEEL-040 proves refinements, every function that uses one is a V0011, so the gap is visible in every run rather than hidden as an assumption.

**Learned:**
- **EXH-001 found a wrong witness on its first volume run.** With an uninhabited constructor in the space, `missing` named a constructor no value could have. A column is now complete when every *inhabited* constructor is named.
- **Mutation testing found four missing tests:**
  - a same-named variant of another enum;
  - struct fields written out of order with different types;
  - the validator's payload rule;
  - T0005's message precision.
  The runner also needed the HIR unit tests in its filter, without which two validator mutants looked like survivors.
- **ASan caught two dangling references before merge,** each a `const Type&` into the type table held while new types were interned, which can move the table (`impl` signatures; a generic payload's `Param` read after `infer`). gcc and clang ran them clean. Both are copies now; the other thirteen such references are used only before any interning.
- **BUG-0031:** an element of a `let` array was an internal error, because the checker left places other than names to "a later ticket". The validator caught it.
- **For KEEL-040:** the ring's `self.buf[i] = x` is "assignment through a reference" (KEEL-042, W4) in the VC today. KEEL-040's acceptance (the ring proves) needs at least field assignment through `&mut self`.
- **Mutations:** 32 (X1 to X10, D1 to D22): 28 caught, 4 equivalent (X3, X4, D12, D14).

**Next:** KEEL-040.

## 2026-11-19: W2 exit: Loops and Arrays
**Wave/slice:** W2 · **Author:** Tom Tarpey · **PR:** W2 exit

**What:** all 13 W2 tickets are Done (KEEL-016, 024, 056, 036, 037, 035, 038, 039, 103, 019, 044, 058, 055). The exit gate (PRD §W2):
- **Binary search, max_of and array sum verified.** `search` in `tests/proofs/must_pass/arrays.kl` is a binary search over a sorted slice, proven with its bounds, invariants and measure. `examples/max_of.kl` proves 15 obligations and `examples/sum.kl` 9, and both run through the codegen matrix. `examples/binary_search.kl` returns an `Option` and `match`es it, which is W3, so it waits.
- **Warm-cache `keel prove` on the examples under 200 ms.** Measured 3 to 7 ms each (add, basics, sum, max_of, hello; release build).
- **Mutation testing kills at least 95%.** 97.8% (351 of 359 scored; 35 equivalent, 8 weak), on every PR (`lane proofs`).
- **Fuzzers for lexer and parser run nightly.** `nightly.yml` fuzzes `lex`, `parse`, `source_map` and `diag_render` for 10 minutes each. KEEL-019's 24-hour gate is still accruing.
- **Checks:**
  - Every law at 100k cases: 41 laws in 9 binaries, none falsified. smt took 869 s.
  - All four presets: dev, release, asan-ubsan, clang.
  - The site and link checks.

**Why this way:** the gate's "binary search" is the corpus's, not the example's, because the example's spec needs `match`. Proving the same algorithm in W2 syntax keeps the gate honest without pulling W3 forward.

**Learned:**
- **The checks that found bugs were the adversarial ones.** TOML-001 found BUG-0030 on its first run. Mutation testing found the poisoned proof cache (KEEL-038) and the weak corpus specs (KEEL-044). A law is worth writing with each clause tied to a way the code could be wrong.
- **What the wave left open:** Q-14 (`loop` and `@may_diverge`) and Q-15 (recursive spec fns in invariants, for KEEL-041). Eight weak mutation survivors wait on Q-15.

**Next:** W3 Data and Laws, starting with its first slice.

## 2026-11-19: KEEL-055 keel.toml, keel new, project discovery
**Wave/slice:** W2 S2.5 · **Author:** Tom Tarpey · **PR:** KEEL-055

**What:**
- **Manual first.** keel.toml(5) now states the TOML subset keel reads, every key with its type, default and wave, FINDING THE PACKAGE, and the D codes. keel-new(1) states what it writes and when it refuses. keel(1), keel-check(1), keel-build(1), keel-run(1) and keel-prove(1) say how a package changes each.
- **`manifest.{h,cpp}`:** keel.toml in two steps, syntax then keys. Every mistake is reported where it starts, and a manifest comes back only when nothing was reported.
- **Finding the package:** with no file, the nearest keel.toml up from the current directory; a directory path must hold one.
  - Build output and the proof cache live under the package root, and the program is named after the package.
  - `build.cc`, `build.opt`, `proof.timeout_ms` and `proof.jobs` apply, and the command line wins over them.
  - `keel run -- args` runs a package with arguments.
- **`keel new`** writes keel.toml, `src/main.kl` (or a proved `src/lib.kl` with `--lib`), an AGENTS.md distilled from keel-agents(7), and a `.gitignore`. It refuses an existing directory before writing anything.
- **`--timings`** now names the worker count, which also makes `proof.jobs` testable.
- **Tests:** 9 unit tests (every D0001 and D0002 message at its place), 5 driver tests, 4 ktests, and laws TOML-001 and TOML-002 (300k cases each before merge). New ledger rows: TOML-001, TOML-002, NEW-001, PKG-001.

**Why this way:**
- **A subset, written down, not a TOML library.** keel.toml has a dozen keys. A hand-written reader of a stated subset gives keel-quality messages at exact places, and an unread construct (arrays, dotted keys) gets a message naming it, never a silent misreading.
- **A file stays a file.** `keel run hello.kl` inside a package still runs that file and reads no keel.toml. Packages are reached by giving no path or a directory, so W1's behaviour and every existing test hold.
- **Paths from the package root.** Building from `src/` and from the root must give the same program, so `.keel/` hangs off the root, not the current directory.

**Learned:**
- **TOML-001 found two bugs in its first second** (BUG-0030). A file with no [package] was reported and still accepted, because that one report bypassed the counter. And a span ran one byte past the text. The law states both halves ("a manifest exactly when nothing was reported", "every place inside the text") because each half caught one.
- **An invisible setting can't be tested.** Ignoring `proof.jobs` (P13) survived, because nothing showed the worker count. Printing it in `--timings` made the setting testable and the timing line more honest: solving time is summed over workers.
- **ASan also checks the tests.** TOML-002 passed every gcc and clang run, then ASan reported a heap use-after-free inside the law itself, in `RC_PRE(!cc || cc->...)` on an optional string. RapidCheck's macros capture their expression for the failure report. Computing the condition as a plain bool first removed it (60k cases clean under ASan). Keep sanitizer-run law bodies to simple expressions inside the RC macros.
- **Mutations:** 30 (P1 to P30), all caught; see the ledger rows.

**Next:** W2 wrap-up.

## 2026-11-19: KEEL-058 Differential and sanitizer lanes for generated C
**Wave/slice:** W2 S2.4 · **Author:** Tom Tarpey · **PR:** KEEL-058

**What:**
- **`tests/run/run_matrix.sh`** now builds keel's emitted C itself (`keel build --emit c`). The builds: gcc and clang at -O0, -O1 and -O2, plus ASan and UBSan at -O0 and -O2. `keel run` and `keel run --release` also run, and every build must print the same thing.
- **Stricter checks:** a build fails on any warning, and a run fails on a non-zero exit or anything on stderr.
- **The lane:** `tools/ci/lane.sh codegen <preset>` runs label `run` in every CI build job, and `test` now leaves that label out. Under `KEEL_CI=1` a missing gcc or clang fails instead of being skipped.
- **The corpus:** `examples/hello.kl`, `add.kl` and `basics.kl` joined it, for 13 programs. `binary_search.kl` waits for `match` (W3).
- **The harness's own tests:** six fixtures from `Inputs/bad_c.sh` (overflow, out of bounds, output by optimization level, output by compiler, quiet exit 3, a warning). Each must stop the matrix.

**Why this way:**
- **Compile the emitted C, rather than set `$CC`.** `keel build` puts `-O1` after `$CC`, so `CC="gcc -O0"` is silently `-O1`. Building the emitted files directly reaches every optimization level without a new, undocumented driver option.
- **Test the harness with bad C, not bad Keel.** keel's C is meant to have no UB, so it cannot show that a sanitizer report stops the run. A stand-in for cgendump that writes one defect can, and each fixture pins one axis of the matrix.

**Learned:**
- **Redundant guards hide each other from mutation.** Ignoring the program's exit status (R6) survived at first, because a sanitizer also writes to stderr and the stderr check caught it. Only a fixture that fails *quietly* tells the guards apart. The same went for `-Werror` (R7): nothing in the corpus warned.
- **Mutations:** 7 of the script (R1 to R7), 6 caught. R4 (dropping the plain -O0 build) is equivalent: the sanitizer builds still include -O0.
- **Zero sanitizer findings** on the 13 corpus programs, gcc 13 and clang 18.

**Next:** KEEL-055.

## 2026-11-19: KEEL-044 Soundness corpora and mutation testing
**Wave/slice:** W2 S2.4 · **Author:** Tom Tarpey · **PR:** KEEL-044

**What:**
- **Corpora:** `tests/proofs/must_pass/` has 33 programs; `must_fail/` has one or more per V-code, each pinned to code and place, plus three soundness traps.
- **`tools/mutate/keel_mutate.py`:** comparisons flipped, constants moved by one, invariants dropped, on keel's own tokens. Claim lines (`requires`, `ensures`, `assert`, `ghost`) and signatures are left alone. Only functions with an `ensures` are scored.
- **Triage:** every survivor is a line in `tests/proofs/mutation/triage.txt`, `equivalent:` (not scored) or `weak:` (scored). An untriaged survivor or a stale line fails the run.
- **The `proofs` lane** runs it on every PR (49 s on 2 cores) and uploads `build/mutation.json`. Score: **97.8%** (351 of 359; 35 equivalent, 8 weak). VC-002 is Tested.
- **Specs strengthened** where survivors showed them loose: `half` is exact, `sign` and `distance` say which branch, `min_index` returns the *first* smallest, `prefix` is bounded below, `odd_sum` became an exact `odd_count`, and `count`, `is_sorted` and `midpoint` pin both answers.

**Why this way:**
- **Two kinds of survivor, scored differently.** An equivalent mutant is not a different program, so counting it would punish correct code; a weak one is a real gap, so it must count. Asking for the kind on every line makes the triage an argument, not a dismissal.
- **Don't mutate claims.** A mutated `ensures` or `assert` is a different spec, not a different program; proving it says nothing about the spec's strength. The first run counted them, and an `assert k < 10` that became `k <= 10` "survived".
- **On every PR, not nightly.** The Testing Strategy planned nightly, but at under a minute the lane fits the 10-minute PR budget, and a spec weakened in a PR is caught in that PR.

**Learned:**
- **Most survivors are equivalent, and they cluster:** ties both branches agree on (`abs`, `clamp`, `min`/`max`), initial values the loop overwrites, redundant invariants. The ones that were not taught more: 81.7% at the first honest run, 97.8% after the specs said what the code does.
- **A recursive spec fn cannot be a loop invariant yet** (Q-15). `n == occurrences(a, key, i)` cannot be kept, because each call site expands one level over different opaque calls. `count` and `digits` state what can be proven; the exact versions wait for KEEL-041.
- **The tool has its own tests:** five `tool-*` ktests on a fixture cover scoring, the weak bar, stale and untriaged lines, and the triage format.

**Next:** KEEL-058.

## 2026-11-19: KEEL-103 `keel explain CODE`
**Wave/slice:** W2 S2.3 · **Author:** Tom Tarpey · **PR:** KEEL-103

**What:**
- **`keel explain V0003`** prints keel-errors(7)'s entry: title, meaning, fix and any example, as plain text, from a copy of the manual embedded at configure time.
- **Input:** any case is accepted (`t0001`), and an unknown code gets a did-you-mean when one code is closest (`V00003`).
- **`--diag=json`** prints one object, for agents.
- **Tests:** a golden, unit tests on crafted manual text, and a driver test that explains every registered code (with DIAG-003, a missing section fails CI).
- **BUG-0028:** LeakSanitizer reported a leak inside libz3 under load. It is suppressed for libz3 only (`tools/ci/lsan.supp`, through the asan-ubsan test preset).

**Why this way:**
- **Embed the manual, do not duplicate it.** The text lives once, in keel-errors(7), which the site renders and DIAG-003 already checks. The binary carries the build's own copy, so `keel explain` cannot drift from the manual or need an install path.
- **Accept any case.** A lowercase code has one obvious meaning. My first draft's example (`V003` suggesting `V0003`) was wrong: `V003` is one edit from both V0003 and V0013, so the tie rule rightly suggests nothing. The manual now gives real examples of both.

**Learned:**
- **The real manual hid a code path.** No entry body has a link, so mutant Y6 (link targets kept) survived until a unit test fed `error_entry` crafted text.
- **A sanitizer failure can be someone else's leak.** SMT-003 passed every case, then LSan reported 3.8 KB allocated inside libz3's allocator, but only while a mutation run competed for the cores. The suppression names the module, so keel's own leaks are still caught.
- **Mutations:** 6 (Y1 to Y6), all caught after the unit test.

**Next:** S2.4, KEEL-044 soundness corpora and mutation testing.

## 2026-11-19: KEEL-039 `--explain`, `--timings` and `--smt-out`
**Wave/slice:** W2 S2.3 · **Author:** Tom Tarpey · **PR:** KEEL-039

**What:**
- **`keel prove --explain f`:** every obligation of `f`, with its code, place, status, goal, and what the path knew there, in Keel syntax (`total@1 == i@1 * (i@1 - 1) / 2`). Human or JSON.
- **`--timings`:** on stderr, the totals, the cache's share (KEEL-038) and the 10 slowest.
- **`--smt-out dir`:** one replayable `.smt2` per obligation, with keel's timeout set and keel's verdict in its header.
- **Underneath:**
  - `logic::to_keel`, a precedence-aware infix printer
  - per-obligation outcomes (status and time) in the proof report
  - the path's slice of the assumptions recorded on each obligation
- **Tests:**
  - `tests/smt-replay/` replays every query the corpus makes, 381 of them, with the z3 binary, and all match keel. It is registered when CMake finds z3, which the CI's pip package provides.
  - `tests/regress/prove/explain.ktest`, a golden in both forms
  - printer unit tests
  - driver tests for timings (structure; times vary) and smt-out (names, headers)
- **Laws:** SMTOUT-001 and EXPLAIN-001.

**Why this way:**
- **Show the path, not the facts.** Every value's range and every definition would bury what matters: requires, branch conditions, invariants, earlier goals. That is the "is the fact I expected there?" question of keel-proving(7).
- **Reconstruct `/` for display only.** Keel's truncating division is encoded with Euclidean `div` and sign cases, which printed as three lines of nested `if`. The printer recognises exactly the shape `trunc_div` builds and prints `a / b`. A bare Euclidean `div` keeps its name, because printing it as `/` would mislead.
- **keel's verdict in each `.smt2`.** It makes the files self-describing for experts, and it is what lets the replay test check every file without keeping a second record.

**Learned:**
- **Write the manual's examples last, from real runs.** The EXPLAIN example I drafted first showed output the printer would never produce. The final one is a real run of sum.kl.
- **The baseline gate caught my own stale test again:** a KEEL-035 expectation that `--explain` was not implemented.
- **Mutations:** 8 (X1 to X8), all caught.

**Next:** KEEL-103, `keel explain` and the errors manual.

## 2026-11-19: KEEL-038 the proof cache
**Wave/slice:** W2 S2.3 · **Author:** Tom Tarpey · **PR:** KEEL-038

**What:**
- **`keel prove` remembers proofs** in `.keel/cache/proofs/`: one empty file per proof, named by a SHA-256 of the normalized query, keel's version and Z3's version.
- **Warm runs:** 16 to 25 ms for the examples (from 45 to 50 ms), and 99 ms for arrays.kl's 87 obligations (from 244 ms). That meets the W2 exit gate (warm `keel prove` on the examples under 200 ms).
- **`--no-cache`** neither reads nor writes the cache.
- **Pieces:**
  - `IProofCache`, `MemoryCache` and `DiskCache` in keel_proof
  - `keel::sha256_hex` in support (NIST vectors)
  - `Toolchain::solver_id`, so a warm run makes no solver at all
- **BUG-0027 fixed:** `-C` must now name an existing directory.
- **Hermetic driver tests and laws:** each process runs in its own fresh directory.
- **Laws:** PROOF-001 (cache transparency) to Tested, and HASH-001.

**Why this way:**
- **The normalized query is the key.** Normalization (KEEL-030) gives alpha-equivalent queries one key. An unchanged function's obligations therefore hit after any edit elsewhere (a driver test edits one body and counts exactly that function's checks), while a changed contract changes its callers' queries and so their keys.
- **Only proofs, and only as empty files.** A failure is always tried again, so nobody sees a stale error. An empty file is whole the moment it exists, so the first version's temporary-file-and-rename was dropped as protecting nothing.
- **The solver's identity comes from the toolchain, not from a solver.** Asking a solver its version means making one, and the warm path should make none.

**Learned:**
- **A persistent cache outlives the bug that wrote it.** Mutant K3 (cache failures too) wrote entries for *failing* obligations into the driver tests' working directory. Every later binary, the correct one included, trusted them: the test's deliberate overflow "proved", and the next four mutants looked caught. Three things changed:
  - every driver test and law process runs in a fresh directory
  - the poisoned directories were removed
  - keel's own version joined the key, so a shipped keel with a cache bug cannot poison the next release's caches

  The baseline gate added in KEEL-035 is what exposed it, because the correct code then failed.
- **A side effect showed the bug no test asserted.** A directory named `--quiet` in the build tree was DRV-001's random `keel prove -C --quiet ...` meeting a cache that creates its directory. `-C` had never been checked to exist (BUG-0027).
- **The `;` guard again:** two new test names. It is doing its job.
- **Mutations:** 9 (K1 to K9), all caught, by the tests meant for them once the suite was hermetic.

**Next:** KEEL-039, `--explain`, `--timings` (with the cache statistics) and `--smt-out`.

## 2026-11-19: KEEL-035 parallel proving, deterministic output
**Wave/slice:** W2 S2.3 · **Author:** Tom Tarpey · **PR:** KEEL-035

**What:**
- **`keel prove -j <n>`:** `keel::ThreadPool` (support), one solver per worker, obligations smallest first. On 2 cores, `-j2` halves arrays.kl's time (0.33 s to 0.16 s).
- **Output does not depend on `-j` or timing:** diagnostics in obligation order, and `--fail-fast` keeping its sequential meaning.
- **`proof::prove`** takes a solver factory, and the driver's `SolverFactory` is passed straight through.
- **keel-prove(1)** updated: what W2 proves, scheduling, and `-j`.
- **Tests:**
  - ThreadPool and engine unit tests, the engine's with a fake solver that answers by name after random delays
  - a driver test counting solvers per `-j`
  - `tests/proofs/determinism-*.ktest`: every corpus file at -j1 and -j16, with and without `--fail-fast`, human and JSON (108 runs)
- **Laws:** PROOF-002 (diagnostics independent of `-j`) to Tested, and POOL-001.

**Why this way:**
- **Report after all workers finish, in obligation order.** Printing as results arrive would show something sooner, but the order would depend on timing: what agents and goldens read must not. Smallest first keeps the wait short.
- **`--fail-fast` is the sequential result.** "Whatever failed first in time" would differ between runs. The earliest failure *in order* is deterministic, and it needs only an atomic minimum: obligations after it are not started, and those before it still run.
- **A solver per worker, made in the worker.** A solver is never touched by two threads, and a run with only unsupported constructs makes none.

**Learned:**
- **A broken baseline makes every mutant "caught".** The first mutation run reported 9 of 9 caught, all by one driver test. That test still expected `-j` to be refused as W2, so it failed with no mutant at all. Rerun against a green baseline, 6 were caught. Every mutation runner now checks its baseline first and refuses to start if it is red.
- **Determinism hides what it guarantees.** Mutants that ignore `-j`, or that keep the calling thread idle, cannot change the output. That is the point. They are caught where the effect is visible: solvers made, and the workers that ran.
- **Equal sizes hid the ordering bug.** The first determinism unit test gave every obligation the same size, so run order was obligation order and mutant P2 (report in run order) survived. Different sizes catch it.
- **Mutations:** 9 (P1 to P9), all caught after the fixes above.

**Next:** KEEL-038, the proof cache.

## 2026-11-19: KEEL-037 arrays, slices, bounds and quantifiers in `keel prove`
**Wave/slice:** W2 S2.2 · **Author:** Tom Tarpey · **PR:** KEEL-037

**What:**
- **`keel prove` proves:**
  - arrays and slices: indexing with bounds (V0004), slicing, `.len`, literals, `[x; n]`, element writes (nested too) and `&[T; n]` passed as `&[T]`
  - `forall` and `exists`, over ranges and typed binders, with automatic triggers and `@trigger`
- **`&mut` arguments:** after the call, the local is what the callee's `ensures` say, with `old` the value before.
- **Counterexamples** show arrays: `a = [0, 0, 1]`.
- **HIR** gets a `Quant` node: validated, dumped, erased, and refused by the C backend.
- **Both W2 examples prove and run:** `keel run examples/max_of.kl` prints 42 (15 obligations); sum.kl prints 55.
- **Corpus:**
  - `must_pass/arrays.kl`: 87 obligations, including binary search, linear search, max_of, fills, slicing and nested arrays
  - `must_fail/V0004-bounds.kl`, `arrays-soundness.kl` (9 claims an unsound shortcut would prove) and `mut-argument.kl`
  - the `array-counterexample` golden
  - V0011's corpus file now holds what is still unsupported: indexing a str, writing through `&mut`, struct fields
- **Laws:** SEQ-001 and QUANT-001.

**Why this way:**
- **Handles and uninterpreted functions, not a new sort.** A `(Seq T)` sort would touch the printer, the normalizer, the evaluator and both solver paths, all tested by laws that assume two sorts. An Int handle with `%len` and `%at` needs none of that. Each fresh handle brings its type's facts, as integers bring their ranges. Every new value is a new handle defined from the old ones, so arrays are values for free.
- **Element facts unguarded by the length.** An element out of bounds is never read. Constraining it is consistent, and it saves a guard in every element fact.
- **`&mut` bound now, proven later.** Making references transparent would have been unsound without it: a caller would keep a local's old value after a callee changed it. Binding the parameter to a fresh value, with `ensures` read against it and `old` against the value before, is the KEEL-042 rule's caller half. It costs one fresh variable per argument.

**Learned:**
- **I was wrong about pure mode.** I designed the quantifier-body pure mode against an unsoundness, and the pure-mode trap was meant to show it. Mutation Q1 (pure mode off) survived, and working it through, the shortcut is not unsound. The global variable an `if` would become is tied to a separate free copy of `i`, which the solver picks adversarially: stronger in goals, weaker in assumptions. It is *incomplete*: true per-`i` facts fail. A must_pass case now pins that (`forall i in 0..3: (if i < 5 { 1 } else { 0 }) == 1`), and the docs say "precision", not "soundness".
- **Triggers are one multi-pattern.** Both the printer and the Z3 path put every trigger in one `:pattern`, so all must match at once. The first automatic choice listed every candidate, far too narrow. It now chooses the smallest covering application; the vc unit tests pin the choice, since proofs rarely notice it (Q7 to Q9).
- **Adjacent sortedness does not prove binary search.** `a[i - 1] <= a[i]` gives `a[i] <= a[mid]` only by induction: two V0011 timeouts. The pairwise form proves at a 500 ms timeout. This is now in keel-proving(7) QUANTIFIERS, and examples/binary_search.kl will need it in W3.
- **The manual's failure example was invented.** keel-proving(7) showed a `= note:` line the prover never writes. It now shows real output, pinned by a golden.
- **Mutations:** 27 (B1 to B17, Q1 to Q9, C1). 20 were caught on the first run. Q1, Q3, Q4 and Q5 were test gaps, now covered. Q7 to Q9 are pinned by unit tests. B12 is equivalent until `&mut` slices are written (W4). B1 did not compile at first.

**Next:** S2.3, KEEL-035 the parallel proof engine.

## 2026-11-19: KEEL-036 loops and termination in `keel prove`
**Wave/slice:** W2 S2.2 · **Author:** Tom Tarpey · **PR:** KEEL-036

**What:**
- **`keel prove` proves loops:**
  - invariants on entry (V0005) and kept (V0006)
  - each local the loop assigns forgotten, except what the invariants say
  - `break` and `continue`
  - termination of every loop (V0007)
  - `for` loops' automatic invariant and measure
- **Termination of recursion:**
  - every call within a cycle of calls (direct or mutual) must shrink the callee's `decreases` below the caller's, lexicographically with several clauses
  - a `while` or a recursive function with no measure is V0007
  - spec fns are checked too
- **The `for` invariant** is now `i == start || (start <= i && i <= end)`, so after the loop the prover knows `i == end`, or `i == start` for an empty range. That is what keel-control(7) already promised.
- **Corpus:**
  - `must_pass/loops.kl`: 79 obligations, including gcd, mutual even/odd, Ackermann and a recursive spec fn
  - one must_fail file each for V0005, V0006 and V0007 (9 termination cases)
  - `must_fail/loops-soundness.kl`
  - the `loop-counterexample` golden
- **Tests:** new vc unit tests, the first for the VC generator. Laws VC-003 and TERM-001.
- **Running:** `keel run examples/sum.kl` proves and prints 55. Its run test moved from `tests/run/unproven/` to `tests/run/sum.ktest`.

**Why this way:**
- **Havoc by fresh versions, not by deleting facts.** Passified values make the havoc free. A modified local gets a new version, and every old fact stays true of the old version. No fact needs to be found and removed, and a fact about a local the loop does not touch is simply still there.
- **Exits are joined by a disjunction of (path, values), not by `ite`.** A condition the prover cannot represent adds nothing to the path. Two exits can then both look possible, and an `ite` would pick one exit's values on the other's path. The disjunction is sound whatever the exits overlap.
- **The condition is evaluated once, at the head.** Its own obligations are then proven under the invariant: once for every iteration, not once per exit.
- **Termination is checked only for calls written in the function.** Calls inside a spec fn's expansion are not the caller's. Checking them would only re-prove two-step decreases. Mutation T20 showed that the corpus could not see the difference, so a unit test now pins one obligation per written call.

**Learned:**
- **Nonlinear arithmetic is the instability to watch.** The first `pairs` test (`c == i * n`) passed alone in 4 s and timed out under `ctest -j8`. Linear arithmetic proves all 79 obligations at a 200 ms timeout. keel-proving(7) now says to keep arithmetic linear, and to look for a product of two variables first when a proof times out.
- **No ticket owned `loop { }`.** The manual describes it and the divergence exemptions, but it does not parse, and `@may_diverge` needs W5's attributes. This is recorded as Q-14 rather than built here.
- **A colliding law ID.** VC-002 was already the 95%-mutation-kill law, and the ledger check caught the duplicate.
- **`decreases a, b` is not the grammar.** keel-syntax(7) has one measure per `decreases` clause, and the manual draft had the comma form. Fixed before any code depended on it.
- **Mutations:** 24 (T1 to T24), all caught. T20 needed the new unit test.

**Laws:**
- VC-001 corpus extended
- VC-003 (the loop rule is sound) and TERM-001 (every proven function terminates) added at Tested
- CEX-001 covers the loop golden

**Next:** KEEL-037 arrays, slices, bounds (V0004) and quantifiers. Then max_of.kl proves.

## 2026-11-19: KEEL-056 C for loops, arrays and slices
**Wave/slice:** W2 S2.1 · **Author:** Tom Tarpey · **PR:** KEEL-056

**What:**
- **The C backend** now emits `while`, `for`, `break` and `continue`, arrays as wrapper structs, `&[T]` as a fat pointer `{ptr, len}`, indexing and slicing (`a..b`, `a..=b`) through any number of references, `.len`, `[a, b]`, `[x; n]`, `&`, `&mut` and `*`, and assignment through an index or a reference. The details are in docs/architecture/09-codegen.md section 8.
- **`%{cgendump}`** (tests/tools/cgendump.cpp) emits C for a program that only type-checks. `run_matrix.sh` takes it as a third argument, to run unproven programs through the full gcc/clang/-O1/-O2/sanitizer matrix.
- **`tests/run/unproven/`:** loops, arrays, slices, and the examples sum.kl (55) and max_of.kl (42).

**Why this way:**
- **Test codegen before the prover can prove it.** `keel build` only builds proven programs, and loops are V0011 until KEEL-036. Waiting would put two tickets of codegen behind the prover, untested. A test tool that skips the proof keeps the user-facing rule intact, since no `--no-prove` flag ships. The cost: those programs must be correct on their own, and the sanitizers catch them when they are not.
- **One conversion, applied at the slots.** `&[T; n]` to `&[T]` has no HIR node. Adding one would mean every lowering site getting it right; instead the backend converts wherever a typed slot meets a value of another type. There are six such slots, and all go through one function.
- **The place is evaluated once.** For `p op= v` the HIR shares the place node between the target and the value's left operand. The backend evaluates the place first and hands that string back when the value reaches the same node. So `a[f()] += 1` calls `f` once, and a run test proves it through a `&mut` counter.

**Learned:**
- **`;` in test names, again.** `for (;;)` and `[T; n]` in doctest names split them into fragments, and the first run "passed" vacuously. The guard test caught it.
- **Clang rejects `if ((a == b))`** (`-Wparentheses-equality`). W1 never hit it: no W1 run test had `==` directly in an `if`.
- **Mutations:** 15 (L1 to L4 loops, A1 to A11 arrays and slices). 12 were caught on the first run. A9 (`*s` of a slice) was a test gap and is now caught. An earlier A12 (array elements converted) was dead code, because arrays cannot hold references, so the code is gone. A11 (`bare()` stripping `(a) + (b)`) is equivalent: no condition the backend emits has that shape.

**Laws:** CG-001 and CG-002 now cover the loop, array and slice corpus.

**Next:** KEEL-036 loops in the prover: invariants, havoc, termination. Then sum.kl moves from `tests/run/unproven/` to `keel run`.

## 2026-11-18: KEEL-052, KEEL-053, KEEL-054 and KEEL-094 `keel build` and `keel run`
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-052, KEEL-053, KEEL-054, KEEL-094

**What:**
- **keel_erase (KEEL-052):** after proving, removes spec fns, lemmas, contracts, asserts, ghost lets and every spec or ghost expression. `residue()` is an independent check that nothing is left, and the erase pass turns residue into an internal error (exit 3). `keel check --dump-exec` prints the erased HIR.
- **keel_cgen (KEEL-053):** C11 for the W1 subset: functions, `let`/`var`, `if`, `return`, calls and every integer and Boolean operator. Names are `keel_<module>_<fn>`, with each local made unique by its id. `#line` directives map the C back to the `.kl` file. Each call is a statement into a temporary, so C's unspecified evaluation order cannot change Keel's left-to-right order.
- **The runtime shim (KEEL-054):** `rt/keel_rt.h` and `rt/keel_rt.c`, with `main` glue, `keel_write` and panic. `keel` carries them inside itself (embedded at configure time) and writes them beside the generated C.
- **`keel build` and `keel run` (KEEL-054):** prove, erase, emit into `.keel/build/c/`, compile with `$CC` (or `cc`), and run. `--release`, `--emit c` and `-o` are supported. The new C0002 means no `fn main`. C0001 (the C compiler failed) exits 4 with the command and its output. `--target` other than native, and `--paranoid`, are refused naming their wave.
- **std.io (KEEL-094):** `use std.io`, then `io.print`, `io.println`, `io.eprintln` and the `_u64`/`_i64` forms of print and println. Without the `use`, N0001's help now says to add the import (it used to suggest `i8`).
- **Tests:**
  - the run matrix `tests/run/`, a differential test: every program is built with gcc and clang at -O1 and -O2 and with ASan+UBSan, all with -Wall -Wextra -Werror -pedantic, and every build must print the same thing
  - smoke tests for hello, add, arguments, build errors and a failing C compiler (a fake `cc`)
  - a codegen golden, unit tests per library, ERASE-001

**Why this way:**
- **Erase, then check for residue independently.** The eraser and `residue()` are written separately, so a bug in one is caught by the other. It costs one walk of the HIR per build.
- **Wrapping operators and shifts go through `uint64_t`.** Signed overflow is UB in C even when Keel defines the result as wrapping. Unsigned arithmetic is defined, and the conversion back is implementation-defined, not UB (two's complement on every target we support). Proven operators are plain C: the proof already rules out overflow.
- **std.io is built in for W1.** The ticket asked for a trusted extern to `keel_write`, but `extern` and `trusted` are W5 (KEEL-080, KEEL-081). So `std.io`'s functions are known to the type checker and lowered to an HIR `Builtin` that the C backend maps to the shim. When `extern` lands, std.io becomes Keel source over it, and programs do not change.
- **`@export` waits for W5.** Item attributes do not parse until KEEL-083, and KEEL-081 owns `@export`. The mangling has one entry point, so the attribute will only add an override there.
- **The runtime is embedded.** Without it, the `keel` binary would need an install tree to build anything. A configure-time copy keeps one source of truth in `rt/`.

**Learned:**
- **The shell drops NUL bytes.** The first run matrix compared `$(...)` outputs, which hid a difference in a program printing `\0`. It now compares files.
- **Unannotated literals in the run corpus are `i32`.** Several test programs meant `u64` and overflowed `i32`. The prover reported V0003, as it should. They are annotated now.
- **The `;` guard caught two of this ticket's own test names.** ctest splits names at `;`, which once made a mutant look like a survivor.
- **Mutations:** 27 (E1 to E8 erase, G1 to G12 cgen, B1 to B7 build and driver), all caught.

**Laws:** ERASE-001 added at Property. CG-001 raised from Stated to Tested (the sanitizer build of the run matrix). CG-002 added: identical output under every C configuration.

**Next:** the W1 exit: all presets, 100k law runs, the site, and the W1 release notes.

## 2026-11-18: KEEL-032, KEEL-033 and KEEL-034 `keel prove`: contracts, safety and counterexamples
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-032, KEEL-033, KEEL-034

**What:**
- **keel_vc:**
  - obligations for every exec function and lemma, by forward symbolic execution over passified values (docs/architecture/07-verification.md section 11)
  - covered: requires, ensures (each clause at each return), assert, calls by contract, spec fn expansion, `old`, `if` joins, short-circuit `&&`/`||`/`==>`
  - every machine operation's safety obligation: V0003 overflow, V0009 division by zero and `MIN / -1`, V0010 casts, V0015 shifts
  - wrapping operators as exact `mod 2^n`, and Keel's truncating division built from Euclidean `div`
- **keel_proof:** each obligation goes to an `ISolver`; each one not proven becomes its V diagnostic, labelled, with a help line and a counterexample in source names.
- **`keel prove <file>`:** `--timeout`, `--fail-fast` and every check option. The W2/W6 options are refused naming their wave. It prints `proved N obligations` on success.
- **Nothing is skipped:** a loop, an index, a quantifier, a struct field or an unrepresentable value is a V0011 naming the construct and its wave.
- **The corpus** in `tests/proofs/`: 5 must_pass files (52 obligations) and 10 must_fail files (one per V code, plus timeout and `--fail-fast`), each pinned to positions. Also a counterexample golden.
- **Examples:** `add.kl` proves; `overflow_bug.kl` fails with V0003 and `a = 1, b = 4294967295`. The other examples get V0011 for their loops, indexing, `match` and structs, which W2 and W3 prove.

**Why this way:**
- **Forward, passified.** Definitions are facts shared by every obligation (a fresh variable's defining equation constrains nothing else), and the path carries conditions and assumptions. So each obligation is `facts ∧ path ⇒ goal`, linear in the code, and an `if` costs one `ite` per changed local.
- **Prove, then assume, everywhere.** After an obligation its goal holds on its path. That is what lets `x + 1` follow `assert x < 10`, and what makes the remainder after `n / d` safe once `d != 0` is proven.
- **Unknown is not "any value".** The first `max_of` run reported V0001 with a "counterexample", because `a.len` of an unrepresentable slice had become "some usize". A value the prover cannot represent is now *unknown*, so a goal that needs it is V0011. Turning "not supported yet" into a false counterexample would be worse than either.
- **One obligation per ensures clause, per return,** so a failure says which promise breaks and on which path.
- **Counterexamples list only what the failure depends on:** the variables in the goal and the path, plus whatever their definitions mention. Every local in scope would be noise.

**Learned:**
- **The internal-error handler earned its keep on day one.** `keel prove` on ring.kl hit an assertion (a `self` parameter has no name symbol) and reported `keel: internal compiler error` with exit 3, not an abort.
- **Mutations:** 30. The first run caught 21; 5 survivors were corpus gaps and 4 mutants did not compile. The gaps: exact wrapping results, a shift of exactly the width, a `nat` bound, a solver timeout, `--fail-fast`, an asymmetric `if` join and an early return that breaks the ensures. Each got a corpus case, and all of those mutants are now caught. V22 (`old(x)` as the current `x`) is equivalent while parameters cannot be assigned; it will matter with `&mut` (W2).
- **The corpus is the law here (VC-001).** A must_fail file pins each code to its position, so "fails, but for the wrong reason" also fails.

## 2026-11-18: KEEL-030 and KEEL-031 the logic IR and the Z3 solver
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-030, KEEL-031

**What:**
- **keel_logic:**
  - hash-consed terms over Bool and Int: literals (128-bit), variables, uninterpreted functions, Boolean and integer operators, Euclidean `div`/`mod`, `forall`/`exists` with triggers
  - builders that simplify only trivial cases, and `well_formed`
  - an SMT-LIB2 printer, a normalizer for cache keys, and an evaluator
- **keel_smt:**
  - `ISolver`, `Limits`, `SolverResult`
  - `make_z3_solver()` on Z3's C API, with timeouts, a resource limit, a seed, models and reasons for Unknown
- **Tests:**
  - unit tests for each part
  - a 56-query conformance suite every solver must pass
  - Z3 parsing every printed script with the expected verdict (KEEL-030's acceptance)
  - laws LOGIC-001 to 003 and SMT-001 and 003

**Why this way:**
- **One term type, hash-consed.** A formula is a Bool term. Pointer equality is structural equality, so `t = t` folds and sharing is free.
- **128-bit literals,** not arbitrary precision: every Keel constant and `2^64` fits. The evaluator reports "no value" past 128 bits instead of being wrong.
- **The normalizer sorts by a key that ignores names, then renames.** Sorting by names and renaming by occurrence depend on each other. With nameless keys, alpha-equivalent queries sort the same way, and an already-normal query sorts to itself. LOGIC-001 found the one subtlety: `(or q q)` collapsed after sorting, which changed the order on a second pass. Duplicates now go before sorting, by node identity, which is sound whatever the names.
- **The evaluator is an oracle, not a solver.** It decides quantifiers only over a small domain, and only when asked. That is enough to check normalization (LOGIC-003) and Z3's models (SMT-001) without trusting Z3.
- **Z3's C API, a fresh context per check.** See docs/architecture/08-proof-engine.md section 10.

**Learned:**
- **Mutations:** 15 in logic, all caught; two needed new unit cases (equal literals, and a quantifier failing only at its domain's end). 14 in smt: 13 caught, and S4 (fresh constants for binders) is equivalent, because in the IR a name under its binder always means the binder. Fresh constants stay as cheap insurance.
- **A `;` in a test name hid a test again.** The model-completeness test was named "...a value; name, ...". ctest split it, so the mutation runner never ran it and S5 looked like a survivor. Renamed. The `core_test_names_have_no_semicolon` guard would have failed the full suite, but mutation runs select tests by regex and bypass it.
- **A script run needs its own timeout.** SMT-003 hung at 2000 cases because Z3 reading a printed script has no limit unless the script sets one. The helper now sets one. Both laws use 200 ms per query: a timeout is Unknown, which they skip, and 10 000 cases take under a minute.
- **`-pedantic` rejects `__int128`** unless it is written with `__extension__`. GCC also warns that a type called `Int` shadows `Sort::Int`, hence `Int128`.
- **Laws:** LOGIC-001 to 003 pass at 100k; SMT-001 and SMT-003 too (KEEL-031).

## 2026-11-18: KEEL-051 the pass pipeline and the error barrier
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-051

**What:**
- **`keel/driver.h`:**
  - `Pass` (name, stage, `needs_clean_input`, `run`)
  - `Pipeline` (runs up to a stage, stops at the barrier or an internal error, times every pass)
  - `CompilerContext` (sources, names, diagnostics, and what each pass leaves)
  - `Toolchain`, the seam `run` builds pipelines through
  - `make_pass(stage)` and `front_end_pipeline()`
- **`keel check` runs through it.** The five passes are lex, parse, resolve, types and lower (with the HIR validator).
- **`--time-passes`** prints `time: <pass> <ms> ms` on stderr for each pass that ran.
- **Internal errors exit 3.** A validator objection, a pass missing its input, or a failed `KEEL_ASSERT` (through a new `set_assertion_handler` in support, which `main` sets) prints `keel: internal compiler error:` and exits 3, with no diagnostics.
- **`main.cpp` is the composition root.** It installs the handler and builds the `Toolchain`.

**Why this way:**
- **The barrier belongs to the pass, not to "the front end".** The design said to stop after a front-end pass with errors. keel-check(1) says every front-end stage runs after errors, because each recovers. Both hold if the barrier sits before the first pass that needs a clean program. Lowering is that pass today; proving and code generation will be.
- **No diagnostics after an internal error.** The state that produced them is suspect, and a half-report reads as the program's fault. keel(1) now says so.
- **Fakes through the seam.** Every barrier, stop and failure case is tested with fake passes. The `Sabotage` pass corrupts the checker's output so the real lower pass must refuse it: the one wiring no real program can reach.

**Learned:**
- **Mutations:** 11, all caught. The validator's wiring (P8) survived until the sabotage test existed: no accepted program makes the validator object, which is the validator's point, so the wiring needs a broken input made on purpose.
- **clang-tidy's unchecked-optional check** turned "a pass ran before its input existed" from a null dereference into an internal error with a message. That case is a misbuilt pipeline, which tests can make.

## 2026-11-18: KEEL-050 the `keel` binary
**Wave/slice:** W0 · **Author:** Tom Tarpey · **PR:** KEEL-050

**What:**
- **`keel`** (`build/<preset>/bin/keel`):
  - `--version` prints `keel 0.0.0 (z3 4.13.4)`, with the Z3 version asked of the loaded library through a new `smt::z3_version()`
  - `--help`, `help [command]` and `<command> --help`
  - global options anywhere on the line, and `--` to end them
  - every keel(1) command in a table with its wave; one that is not built exits 2 naming its page and wave
  - unknown commands and options get a did-you-mean by the keel-modules(7) rule
- **`keel check <file>`:** lex, parse, resolve and type-check, then lower and validate the HIR of a program with no errors (exit 3 if the validator objects). Options:
  - `--dump-tokens`, `--dump-ast` and `--dump-hir`
  - `--stop-after=lex|parse|resolve|types`
  - `--diag`, `--color` (`auto` honours the terminal and `NO_COLOR`), `-q` and `-C`

  With no file it looks for `keel.toml` and reports D0003 when there is none.
- **Tests moved to `keel`:** the lexer, parser and HIR goldens (52 files) and the three manual smoke scripts. `tests/tools/lexdump` is gone. `parsedump` keeps only `--parens` and `--print`, `checkdump` only `--types`, so each dump has one implementation.
- **Tests:**
  - `keel_cli_matches_manual`, which compares the binary with keel(1) and each command's page, and runs `keel --version` in CI (KEEL-002's last item)
  - unit tests through `run()` with string streams
  - laws DRV-001 and DRV-002

**Why this way:**
- **`run(args, io)` does everything; `main` only asks the OS.** Every exit code, message and colour decision is testable in-process, and the laws can run 100 000 command lines in a second.
- **Two kinds of exit 2.** An invocation problem is one `keel:` line on stderr and nothing on stdout, so `--diag=json` output is never corrupted. A project problem is a `D` diagnostic, in the chosen format. DRV-001 says exactly this, after its first version, which said "always on stderr", failed on `keel check` with no `keel.toml`.
- **`--stop-after`.** keel-check(1) had dumps but no way to ask for one stage's diagnostics. The 35 parser tests need exactly that, and the architecture's pipeline already has a stop-after. A dump implies its stage. A dump with `--diag=json` is refused, because keel-diagnostics(5) promises stdout holds only JSON lines.
- **Paths as given.** keel-diagnostics(5) says diagnostics name files as given, so goldens run `keel -C %S check Inputs/x.kl`. The only golden change was `Inputs/` in front of two file names.
- **The table is checked against the pages.** Each command's wave in `commands()` must equal its page's **Available** line, and `--help` must list keel(1)'s table in order. Neither can drift.

**Learned:**
- **Mutations:** 20, all caught. The first run left 4 survivors: the suggestion threshold and ties (DRV-002 made only one-edit typos, which are always within the limit, so it now makes one to three), a warnings-only file exiting 0, and `--`.
- **A regex replace with `re.S` matched across functions** and turned one `return fail(...)` into a `bool`, so `keel prove` exited 0. The matrix of invocations I ran by hand caught it before any test existed. Use whitespace-tolerant literal edits, not `.*?` over a file.
- **BUG-0024 is found and fixed.** It recurred on the clang build in the final preset run, and its output was lost again. Rerunning that binary in a loop caught it on run 38 with the seed kept, and the seed crashed every time. The cause: a quantifier accepted `self` as a binder, which has no type, so `keel check` crashed on `forall (self): true`. It was rare, not flaky. Quantifier binders now refuse `self` (P0002).
- **Laws:** DRV-001 and DRV-002 pass at 100k.

## 2026-11-18: KEEL-024 arrays, slices, references, ranges and `for`
**Wave/slice:** W2 · **Author:** Tom Tarpey · **PR:** KEEL-024

**What:**
- **Types:**
  - `[T; n]` (with `n` a literal or a `const`), `[T]`, `&T`, `&mut T` and `Range<T>` are real types in the TypeTable, printed as they are written (`& &u8`, since `&&` is the operator)
  - indexing takes a `usize` and gives an element, or takes a range and gives a slice, through any references
  - `.len` is a `usize`; a `str` indexes as its bytes
  - array literals take their element type from an expected `[T; n]` or their first non-literal element, `[]` needs an expected type, and `[v; n]` repeats
  - the only conversions are `&[T; n]` as `&[T]` and `&mut T` as `&T`
  - `for` needs a range (else T0001) and its variable, like a quantifier's, has the range's element type
- **HIR:** Index, Array, Repeat and Len nodes; `&`, `&mut`, `*` and `..` lowered; assignment to elements and through `&mut`; `for` desugared to a block with the bounds bound once, a `var`, and a `while` with a generated invariant, a generated `decreases` when the user gave none, and a `step`. The validator checks each new node.
- **Tests:**
  - unit tests per rule
  - validator bad trees for every new rule
  - a HIR golden (`regress/hir/sequences.ktest`)
  - the typed generator now makes elements, lengths, dereferences, array literals and `for` loops, so TC-001, TC-002, MODE-001, TY-001 and HIR-001 cover them
  - the AST generator makes nested references
- **W2 examples:** binary_search and max_of type-check and lower (acceptance). binary_search now writes `let xs: [u32; 6]`, because an unannotated literal array is `[i32; n]` (keel-types(7)).

**Why this way:**
- **The step is a field of `while`, not the end of the body.** `continue` would skip a step written into the body. HIR now says what runs after `continue`, and so will the C backend (KEEL-056).
- **`0u8..=255` must end, not overflow.** The inclusive loop breaks at its last value before stepping. The generated invariant is `start <= i && (start <= end ==> i <= end)`, which stays true for an empty range like `5..3`; `a <= i <= b`, as the design sketched, is false on entry there. keel-control(7) said the loop ends with `i == n + 1` for `0..=n`, a value that may not exist; it now says what the desugaring gives.
- **`&&` stays the operator.** I first made the parser read `&&x` as two references, then found keel-syntax(7) rules that out on purpose and fmt prints `& &x`. I reverted it; the type printer and fmt now print nested references with the space.
- **Read the place once.** `a[i] += 1` shares one place node between the read and the write instead of copying it, so `a[f()] += 1` cannot call `f` twice later.

**Learned:**
- **Bugs found:** BUG-0025 (`0usize` was an `i32`: the checker split a literal's suffix at its last `u` or `i`), found by my own test of `for i in 0usize..=3`; BUG-0026 (fmt printed `& &u8` as `&&u8`, which does not parse), found by `fuzz_replay_parse` on the new golden input. The generators had no `usize` literal and no nested reference, which is why no law saw either. Both now do.
- **One mistake, one message, again:** `[true, 1, 2]` reported each literal; elements after the first wrong one are now only inferred.
- **Mutations:** 32, all caught. The first run left 9 survivors: 8 validator rules with no bad tree, and a user's `decreases` that no golden showed. Each got a test.
- **Laws:** TC-001, TC-002, MODE-001, TY-001 and HIR-001, with the wider generator, and PARSE-001 with nested references, at 100k.

## 2026-11-18: KEEL-023 HIR and the HIR validator
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-023

**What:**
- **keel_hir:**
  - a typed, moded tree (`hir::Module` of functions, consts, locals, expressions and statements), plus `hir::validate` and `hir::dump`
  - the type representation moved here from keel_types, and `DefId` moved to support, so hir → ast still holds
- **Lowering** (`types::lower`):
  - names become locals or items
  - `x op= e` becomes `x = x op e`
  - comparison chains become `&&` with each shared operand bound once
  - `T.MIN` and `T.MAX` become their values
  - a lemma called as a statement is a ghost statement
  - later-wave constructs are Opaque nodes that keep their AST
- **`checkdump --hir`** prints the HIR (until `keel check --dump-hir`, KEEL-050). `checkdump` lowers and validates every program that checks, and exits 3 on a problem.
- **Tests:**
  - goldens for `add.kl` and a desugaring input
  - validator unit tests that build bad trees by hand
  - `hir_validates_every_accepted_input`, over 59 accepted inputs among every example, seed and regress file (the acceptance criterion)
  - law HIR-001

**Why this way:**
- **The validator re-derives the rules; it does not ask the checker.** It sees only types, modes and shapes, so a lowering slip or a checker slip that produces a wrong tree is caught, and the hand-built bad trees prove each rule fires.
- **Opaque, again, and counted.** HIR-001 requires generated W1 programs to lower with **no** Opaque node, so "not lowered yet" can never hide a W1 construct.
- **Move the types, not the layers.** HIR must name types and definitions. Moving `TypeTable` to keel_hir and `DefId` to support kept the layer graph as designed, instead of adding an upward edge.

**Learned:**
- **Mutations:** 9, all caught. H4 (parameters lowered as items rather than locals) is caught only by the goldens: the validator cannot know what kind of definition an item refers to. Worth a rule once HIR carries definition kinds (KEEL-026).
- **Laws:** HIR-001 passes at 100k, as do TC-001, TC-002, MODE-001 and TY-001 on the same binary.

## 2026-11-18: KEEL-022 modes: exec, ghost and spec
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-022

**What:**
- **Manual first:**
  - keel-arith(7) lists exactly where arithmetic is mathematical, and defines `int` and `nat`.
  - keel-contracts(7) MODES: the three modes, what each may use, and T0010/T0012.
  - keel-errors(7) T0010 and T0012 sharpened.
- **A mode pass after type checking:** every expression gets a `Mode`, an independent validator (`mode_violations`) backs the law, and `checkdump --types` shows `[spec]` and `[ghost]`.
- **T0010:** compiled code using any of these:
  - a ghost variable
  - a `spec fn`
  - a lemma for its value
  - a law
  - `forall`/`exists`, `==>`/`<==>`, `old` or `result`
- **T0012:** a spec-only type held by compiled code.
- **Acceptance:** `requires a + b <= u32.MAX` types as math (`a + b : int [spec]` in the `add.kl` and `basics.kl` goldens), and using a spec value in exec code is T0010 (`regress/types/T0010.kl`).
- **Laws:** MODE-001 and TY-001 (the ledger's oldest Stated law, now a Property). The typed generator now gives every program a ghost variable and a spec function per type.

**Why this way:**
- **A separate pass, not more flags in the checker.** Types and modes are separate questions, and the pass needs only the resolution and the AST. The checker keeps the one mode fact it needs to type correctly: integers are mathematical outside exec.
- **Report the innermost offence, then call it exec.** `let x = f(before) + 1` names `before` once and says nothing about `f(...)` or `+`. That is "one mistake, one message" again, and K6 shows the law notices when it is broken.
- **A lemma call is a statement.** keel-spec(7) already said "call a lemma as a statement". Making that statement ghost is what lets `sorted_prefix(a, mid)` sit in an exec body.
- **`assert` is spec,** because keel-contracts(7) says it is proven and never run.

**Learned:**
- **Nothing in the mode rules surprised the laws:** 11 mutations, all caught on the first run. The design time went into the manual table, and it paid off.
- **An unexplained PARSE-009 segfault** (BUG-0024, open) appeared once in a full run and not in 120 000 cases since. It is recorded with what is known and how the next occurrence will leave its seed.

**Laws:** MODE-001 and TY-001 pass at 100k, and TC-001 now also asserts that clean programs have no mode violations.

## 2026-11-18: KEEL-021 type checker core
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-021

**What:**
- **Manual first:**
  - keel-types(7) TYPE CHECKING: literals, `let`, no implicit conversions, `as`, the operator table, `if`, blocks, `never`, calls, assignment, `T.MIN`/`T.MAX`, and mathematical integers in contracts.
  - keel-errors(7): T0001, T0002 and T0006 sharpened.
- **keel_types:**
  - a hash-consed `TypeTable`, and `check(module, resolution)` giving a `Typing` (a type for every expression and every typed definition)
  - T0001 to T0004 and T0006, each naming expected and found
  - the resolver now records `Def.is_mut` for `var`
- **`%{checkdump}`** prints every expression's type, for goldens, until `keel check --dump-types` (KEEL-050).
- **Tests:**
  - a regress test per W1 T code
  - type goldens for `add.kl`, `hello.kl` and `basics.kl` (the acceptance programs)
  - 12 unit tests, including "every example type-checks"
  - laws TC-001 and TC-002, on programs from a new typed generator (`tests/harness/typed_gen.h`)

**Why this way:**
- **Local and bidirectional,** as the architecture says: no inference variables. The one extension is *flexible* expressions (made only of literals), which take their type from whatever they meet. That keeps `if c { 0 } else { n }` natural without global inference (BUG-0022).
- **Mathematical integers in contracts now, modes later.** `ensures result == n * (n + 1) / 2` has to type-check today, so spec contexts mix integer types and give `int`. The flow rules between exec, ghost and spec (T0010, T0012) stay with KEEL-022.
- **Opaque, not wrong.** Imports, references, arrays, ranges, structs, enums and `match` belong to later tickets. Typing them as Opaque (compatible with everything, children still walked) means no false errors, and an honest `{not yet typed}` in the dump. That is also how `hello.kl` type-checks before std exists.
- **Record the type found.** `Typing` stores what an expression is (`u64.MAX` is `u64`), not what its context wanted. HIR (KEEL-023) needs the former.

**Learned:**
- **TC-001 found a design flaw on its ninth case** (BUG-0022), in a rule the unit tests thought was finished.
- **TC-002 found three different cascades** (BUG-0023). The law is cheap to state and hard to satisfy, which is the point.
- **Mutations:** 20, 19 caught after two new tests. M13 (report a literal-only mismatch once) became equivalent once the `if` rules were right, so that code was removed. M10 (`if` without `else` is `()`) and M14 (no second message after L0004) survived until a test named each case.

**Laws:** TC-001 and TC-002 (Property) pass at 100k.

## 2026-11-18: KEEL-020 resolver: scopes and DefIds (single module)
**Wave/slice:** W1 · **Author:** Tom Tarpey · **PR:** KEEL-020

**What:**
- **Manual first:**
  - keel-modules(7) NAMES IN A MODULE: lookup order, one namespace, shadowing, where `result`/`old`/`self`/fields/`expect` are valid, bare variants, the "did you mean" rule, and no N0001 after a lost item.
  - keel-modules(7) PRELUDE lists every name exactly.
  - keel-errors(7): N0001 to N0007 sharpened, and **N0007** (`self` outside a method) is new.
  - std.spec(3): the spec types are built in.
- **keel_resolve:**
  - two passes over one module (declare every item, then resolve each body) with a stack of scopes
  - output: a `DefTable`, a node→`Use` map and a node→`DefId` declaration map
  - reports N0001 (with suggestions), N0002, N0005, N0006, N0007 and W0003
- **`%{resolvedump}`** (tests/tools/resolvedump.cpp) prints every use and its target, for goldens, until `keel check --dump-names` (KEEL-050).
- **Tests:**
  - a regress test per single-module N code, plus W0003
  - goldens for `door.kl` and `ring.kl`
  - 14 unit tests, including `prelude_matches_manual` and "every example that parses resolves with no N error"
  - laws RES-001 and RES-002

**Why this way:**
- **Bare variants are deferred, not guessed.** keel-types(7) makes `Open` for `State.Open` depend on the expected type, which the resolver does not know. Reporting N0001 would be wrong, and picking an enum would be a guess; recording "deferred" leaves it to the type checker (KEEL-026).
- **One namespace** for items, types and values: a module is small enough that two kinds of `Point` only confuse, and N0002 is simpler to explain.
- **No N codes inside a broken item, and no N0001 after a lost one.** Otherwise one syntax error (`let (a) = 1`) produces a second message (`unknown name a`), against keel-errors(7).
- **Package roots are not in scope** (`std.io.File` needs `use std.io`), so every name's origin is visible at the top of the file (P4).

**Learned:**
- **RES-001 found a design flaw, not a coding slip** (BUG-0021): "first definition wins" made meaning depend on item order.
- **The unit tests found two slips:** shadowing in one block was reported as N0002, and a candidate one edit past the suggestion limit tied with the "none yet" sentinel.
- **RES-002 needed care to be honest.** It enumerates names with the AST walk, not the resolver's own traversal. A use of `Shape.Rect` is recorded at `Rect`, so the law checks the written path's extent, not just its first character.
- **Mutations:** 23, all caught after three new tests. Q3 and Q4 (outer scopes first, oldest binding first) survived until tests pinned which definition a use reaches. Q19 (errors inside broken items) survived until a test used a statement the parser really loses.

**Laws:** RES-001 and RES-002 (Property) pass at 100k.

## 2026-11-18: KEEL-019 lexer and parser fuzz targets: seeds, dictionary, crash filing
**Wave/slice:** W2 · **Author:** Tom Tarpey · **PR:** KEEL-019

**What:**
- **Both targets already existed** (KEEL-010, KEEL-012). This ticket gives them what makes long runs pay off.
- **Seeds from the repository's own Keel:** `tools/fuzz/seed_corpus.py` writes every example, every manual block and every regress input into the lex and parse corpora as `seed-*` (232 each). It also writes `keel.dict` from the lexer's token tables. `fuzz_seeds_are_current` (FUZZ-003) fails when they fall behind. The hand-copied seeds went stale twice this session (`ring.kl`, `door.kl`), so they are gone. Hand-written ones remain.
- **Crash filing:** a failed nightly or long run calls `tools/ci/lane.sh report_crash`, which files one `fuzz-crash` issue per distinct input. A recurring input gets a comment instead, and a failure with no input gets its own issue. `fuzz_crash_filing` (FUZZ-002) drives the script against a fake `gh`.
- **Long runs:** `fuzz-long.yml`, started by hand, fuzzes one target for up to 330 minutes.
- **Two guardrail laws grew, deliberately:**
  - CI-003: a workflow only a person can start gets 360 minutes.
  - CI-004: `issues: write` is allowed where no push or PR can start the workflow.
  - Both new allowances are checked by negative cases.

**Why this way:**
- **Generated seeds, a committed check.** The fuzzer should start from the newest syntax the day it lands. A check that compares the committed seeds with the generator's output makes that automatic, the same way goldens work.
- **The dictionary is read from `lex.h`,** not written by hand, so a new keyword reaches the fuzzer with no extra step.
- **One issue per input, keyed by its hash,** because a crash that recurs every night would otherwise open a new issue every night and train everyone to ignore them.

**Learned:**
- **The dictionary matters at once.** In 20 minutes, parse coverage rose from 3,567 to 3,815 edges (1.38M runs) and lex to 956 (2.82M runs). The log shows dictionary entries in most of the steps that found new coverage.
- **No crashes, and no law violations** (the targets check PARSE-001 to 004 and LEX-001 to 003).
- **The 24-hour gate is not met.** This session contributed 0.33 h per target. The gate accrues through `fuzz-long.yml` runs, about five of 330 minutes per target, logged here.

**Laws:** FUZZ-002 and FUZZ-003 are new (mutations Z1 to Z6, all caught). FUZZ-001 now lists the lex and parse replays. CI-003 and CI-004 were extended.

**Fuzz hours toward the W2 gate (lex / parse):** 0.33 / 0.33 (local, 2026-11-18).

## 2026-11-18: KEEL-018 syntax: spec fn, law, lemma, ghost, reveal, by
**Wave/slice:** W3 · **Author:** Tom Tarpey · **PR:** KEEL-018

**What:**
- **Manual first:**
  - keel-spec(7): every example is a tagged, complete program; the lemma-call and `ghost let` fragments became small functions.
  - keel-fmt(1) LAYOUT rule 15: a law's rule on its line, `by` on the next.
  - keel-lexical(7): `spec` is an item keyword.
  - keel-tour(7): the laws section is canonical, like `door.kl`.
- **AST, parser, printer, walker, generator:**
  - `spec fn`, `lemma` and `spec lemma` (modes on `FnItem`)
  - `law name(params): rule [by { … }]`
  - `ghost let`, and `reveal path [with fuel n]`
- **Examples:** `door.kl` and `binary_search.kl` now parse whole and have goldens identical to their source apart from comments. `bitmap_alloc.kl` parses too, but its long `ensures` line waits for line breaking (KEEL-100).
- **All W3 manual examples parse:** 23 blocks. The KEEL-017 wait list is empty.

**Why this way:**
- **Modes are flags on `FnItem`, not new item kinds.** A `spec fn` and a `lemma` have the same shape as a function (parameters, contracts, body). The checker (KEEL-022) gives them their meaning; the parser only records which words were written.
- **`spec` joins the item keywords; `trusted` does not.** `spec` only ever starts an item. `trusted { }` is also a statement (W5), so a line starting with it cannot end a block's recovery.
- **`by` on its own line,** because keel-lexical(7) already treats a line starting with `by` as a continuation. The proof reads as a block under the rule it proves, and the rule stays on one line where a reviewer reads it.

**Learned:**
- **The first build failed 58 tests from one condition:** "`fn` on the same line" was meant only after `spec`. The goldens and typo tests turned a one-word slip into an immediate, obvious failure.
- **Laws:** PARSE-001, 002, 004 and 009 generate every new form, and pass at 100k.

## 2026-11-18: KEEL-017 syntax: struct, enum, match, patterns, type aliases, impl
**Wave/slice:** W3 · **Author:** Tom Tarpey · **PR:** KEEL-017

**What:**
- **Manual first:**
  - keel-syntax(7): type arguments are W3, a cast's type is a plain path, and an impl's items are indented.
  - keel-fmt(1) LAYOUT rules 12 to 14.
  - keel-lexical(7): an item line always starts a new statement, and a line break separates braced-list elements even after `>`.
  - keel-types(7) and keel-control(7): examples made canonical and tagged.
- **AST, parser, printer, walker, dump, generator:**
  - items: `struct` with an `invariant`, `enum`, `type X = T where P`, `impl [Trait for] T`, `test "name"`
  - parameters: `self`, `&self`, `&mut self`
  - types: arguments, with `>>` split
  - expressions: struct literals and `match` with guards
  - patterns: wildcard, literal (negative too), binding, path, tuple, struct and range
- **P0003:** a struct literal where `{` would start a block (an `if`, `while` or `match` head, a `for` range, a contract, a loop clause, an invariant, a `where`) is reported, then read anyway. The printer keeps the parentheses that avoid it.
- **Examples:** `ring.kl` and `door.kl` are canonical. `bitmap_alloc.kl` had a line starting with `&&`, which the newline rule reads as a new statement; the `&&` now ends the line before.
- **Manual examples:** every W3 block parses except one tour block that uses `law`. `parse_manual_examples` names it as waiting for KEEL-018.

**Why this way:**
- **Struct literals off in heads, on in brackets,** as in Rust. Each side keeps the rule in one RAII guard (`StructLits` in the parser, `head()`/`open()` in the printer), so the two cannot drift. The law checks they agree.
- **A cast takes a plain path,** so `x as u8 < y` stays a comparison. Generic casts are rare, and `(x as T)` reads better anyway.
- **Indentation ends an impl (BUG-0019).** Keel already reads layout (newlines). Making the canonical indentation meaningful was the only way to keep a lost `}` from eating the file, and it costs a correct program nothing.

**Learned:**
- **The fuzz corpus found the worst bug first.** The replay of committed examples hung on the first `match` (BUG-0017) before any law ran.
- **Laws found three real grammar problems:** the `>` line end (BUG-0018), the impl gap (BUG-0019), and a `>>` leak that only showed at 100k (BUG-0020).
- **Mutations:** 20, all caught after one fix. X14 (stopping item recovery at the impl's `}`) survived because the first-column rule already gives the same trees, so that code is gone. X17 (byte order mark) survived until `lex/in_first_column` got a BOM case.

**Laws:** PARSE-001, 002, 003, 004, 008 and 009 cover W3 nodes, and pass at 100k. NL-001's model gained the item-line rule. PARSE-005 now checks W3.

## 2026-11-18: KEEL-016 syntax: loops, arrays, ranges, quantifiers
**Wave/slice:** W2 · **Author:** Tom Tarpey · **PR:** KEEL-016

**What:**
- **Manual first:**
  - keel-syntax(7) has W2 tags on `old` and quantifiers.
  - keel-control(7) has a real, tagged `while` example in place of `{ ... }`, plus `break`/`continue` semantics.
  - keel-fmt(1) LAYOUT gains rule 5 (loop clauses) and two refinements found while printing the W2 examples: ranges touch their operands (`0..n`), and one-statement branches and loop bodies stay on one line.
  - `const` is an item keyword.
- **AST, parser, printer, walker, dump, `parenthesize`, generator:** loops with `invariant`/`decreases` clauses, `break`, `continue`, `&T`/`&mut T`/`[T; n]`/`[T]`, `const` items, array and repeat literals, `old(e)`, `forall`/`exists` with range or typed binders and `@trigger`. A function contract on a loop is P0004.
- **All W1 and W2 manual examples parse** (12 blocks). `examples/sum.kl` and `max_of.kl` print back exactly as written, apart from comments.

**Why this way:**
- **A quantifier's body reaches as far as it can,** as in mathematics. The printer wraps a quantifier used as an operand, so `(forall i in r: p) && q` keeps its meaning.
- **A slice is an index by a range,** so no new node. The checker decides what `a[i..j]` means.
- **The layout rules came from the examples.** Printing `max_of.kl` gave `0 .. a.len` and a three-line `if` where the manual has `0..a.len` and one line. The canonical form should match how the manual already writes Keel, not the other way round.

**Learned:**
- **The `-Wswitch` guard paid off at every layer.** Adding nine node kinds broke the build in the walker, the printer and the generator until each handled them. Nothing could silently skip a new node *kind*.
- **The round-trip law cannot see a field the walker forgets.** Both sides of `≅` come from `walk()`, so a walker that skips loop clauses (mutation W9) agrees with itself. Only an S-expression unit test caught it, so unit tests that spell out the full tree stay necessary next to the law. 10 W2 mutations, all caught.

**Laws:** PARSE-001, 002, 008 and 009 extended to W2 nodes (the generator covers them), all passing 100k.

## 2026-11-18: KEEL-015 parser error recovery
**Wave/slice:** W1 / S1.1 · **Author:** Tom Tarpey · **PR:** KEEL-015

**What:**
- **keel-errors(7)** "One mistake, one message"; **keel-lexical(7)** "Items always start fresh".
- **The parser:**
  - quiet after an error until the next statement, item or list comma;
  - recovery stops at a line starting with an item keyword;
  - a missing `:` still reads the type;
  - did-you-mean hints for misspelled keywords;
  - `ast::has_errors` for later stages.
- **The lexer:** `statement_breaks` resets its bracket tracker at item lines. `starts_item_line` and `literal_closed` are the sanctioned queries for the parser.
- **The typo corpus:** 30 single-mistake files generated from one base program by `make_typos.py`; positions are computed from the anchored token. All give exactly one diagnostic.
- **Law PARSE-009, locality:** after a one-token edit in one item of a random program, every other item's tree is unchanged. It passes 100k.

**Why this way:**
- **The real bug was a pure function seeing a broken program.** `statement_breaks` is computed before parsing. An unclosed `(` made every later newline "inside parentheses", so one missing `)` broke the rest of the file. Resetting at item lines fixes it at the source, and is a no-op for correct programs, which can never start a line with `fn` inside `( )`.
- **Locality is the property; "one diagnostic" is the symptom.** 30 typos sample the space. PARSE-009 checks that damage never leaks into a neighbouring item, which is what makes later stages' "skip broken items" sound.
- **The comma rule came from a test written in KEEL-012.** Quiet-per-statement silenced the second of two independent mistakes in one parameter list. That test held the line.

**Learned:**
- **Most of the work was done before this ticket.** 20 of 30 typos already gave one diagnostic. Measuring first showed exactly which 3 root causes the other 10 shared.
- **A lenient check hides failures.** My first comparison accepted "starts with the expected diagnostic", which hid six cases with extra diagnostics. It now requires equality, the same as ktest.
- **Equivalent mutant again means dead code.** R11 showed the skip after a missing body was redundant, so it was removed.

**Laws:** PARSE-009 added at `Property`; PARSE-007 now cites the typo corpus. 12 recovery mutations: 11 caught, R11 equivalent (the code was removed).

## 2026-11-18: KEEL-014 AST printer and the round-trip law
**Wave/slice:** W1 / S1.1 · **Author:** Tom Tarpey · **PR:** KEEL-014

**What:**
- **keel-fmt(1) LAYOUT:** ten rules for the canonical layout. The ticket said "no manual page", but layout is what users see from `keel fmt`, so manual first anyway.
- **`keel::fmt::print`** in `keel_fmt`: every W1 node, expressions on one line with the fewest parentheses the grouping needs.
- **One precedence table:** `ast::op_info`, moved out of the parser, so parser and printer share it.
- **A RapidCheck generator of well-formed W1 trees** (`tests/harness/ast_gen.h`): value descriptions, built into arena nodes, with lazy recursion.
- **PARSE-001** passes 10k cases (acceptance) and 100k before merge. The parse fuzz target round-trips every input that parses (330k runs clean).
- **Tests:** 7 unit test cases (one per rule group); goldens for a messy file and the three W1 examples; the keel-fmt(1) LAYOUT example must already be canonical.

**Why this way:**
- **One-line branches stay one line** (`if x < 0 { -x } else { x }`). Expanding them broke keel-style(7) rule 1 on `basics.kl`, so this rule was decided now, not deferred to KEEL-100. Function bodies always open a line, so `hello.kl` keeps its shape.
- **`≅` ignores parentheses and meaningless `;`,** because the printer adds parentheses that the parser then keeps, and drops `;` that change nothing. A `;` that makes an expression a statement instead of the block's value is kept, and the law checks that.
- **Comments are KEEL-100's job.** They are trivia, not AST nodes. The printer keeps only `///`, read from the source by span.

**Learned:**
- **A law that passes on the first try needs mutants before trust.** PARSE-001 passed 100k cases at once. 14 printer mutations proved it can fail: 9 were caught by the law alone, the rest by unit tests and goldens.
- **An equivalent mutant can mark a style choice.** Wrapping an `if` used as a condition (F14) changes nothing the parser cares about. It is now a stated LAYOUT rule with a test, not untested code.
- **Read the manual you wrote.** ktest(1) says `EXPECT-*` applies to the last `RUN`; my first examples golden silently checked only one of three files.
- **Three times is a guardrail.** A `;` in a test name broke ctest discovery again, so a smoke test now forbids it, with a planted canary to prove it fires.
- **W4 note:** after `as`, a dotted path is a type, so `x as u64.max(y)` is the type `u64.max` followed by junk. Writing it as `(x as u64).max(y)` is correct, and generics (`as T<...>`) will need the same care.

**Laws:** PARSE-001 `Stated` → `Property`. 14 printer mutations (F1 to F14), all caught.

## 2026-11-17: KEEL-013 prefix and postfix operators, casts, the precedence law
**Wave/slice:** W1 / S1.1 · **Author:** Tom Tarpey · **PR:** KEEL-013

**What:**
- **keel-syntax(7):**
  - the grammar's bottom three levels as `postfix`, `prefix` and `cast = prefix { "as" type }`; my KEEL-012 draft allowed `as` only once;
  - an examples table for every non-obvious grouping (`-x.abs()`, `-x as u64`, `a * b as u64`, `&mut a[i]`);
  - `&&x` is always the logical operator, and a line may not start with `as`.
- **AST:** `Unary` (`- ! * & &mut`), `Cast`, `Index` (a slice is an index by a range, decided in HIR) and `Try`.
- **`ast::parenthesize`:** prints any expression with every grouping explicit. `parsedump --parens` exposes it.
- **Parser:** `cast()`, `prefix()` and `postfix()` are the bottom three precedence levels. Prefix recursion has the P0006 depth guard.
- **`examples/basics.kl` parses** with no diagnostics (acceptance), with a reviewed golden of each contract's grouping.
- **Every level pair:** 213 expressions. `regress/parse/precedence.ktest` is the readable golden; `parse/every precedence level pair matches the model` checks each line against the oracle.
- **Law PARSE-008:** random expressions over every operator, compared with an independent **shunting-yard** model of the manual's table (`tests/harness/prec_oracle.h`). That is a different algorithm from the parser's precedence climbing.

**Why this way:**
- **A different algorithm as the oracle.** If the oracle re-implemented precedence climbing, it could share the parser's mistakes. Shunting-yard with the table typed in from the manual can't.
- **The golden is checked, not just reviewed.** 213 lines are too many to verify by eye, so a unit test runs every line through the oracle, and the golden is there for readability and drift.
- **A slice is not a node.** `a[i..j]` is `Index` with a range index; HIR decides what that means. The AST stays faithful to the source.

**Learned:**
- **The oracle's token language must match its inputs exactly.** My input generator wrote `& mut` where the oracle expects the single token `&mut`, and the oracle threw. The checker found the bug in the *test data*, not the code.
- **Depth counts need care at the boundary.** P0006 fires one column earlier for `-` chains than for parentheses, because `expr()` already counts as level 1. The test now says why.
- **A mutation that survives a law shows what the law's generator misses.** Q8 (index spans) was caught only by the fuzz corpus. PARSE-002's random soup almost never got past an item header, so it rarely built an index at all, and that weakness dated from KEEL-012. The soup is now wrapped in a function body two times out of three. Q8 is caught by the law alone, and the four laws still pass 200k cases on the stronger input.
- **Bound generators by what the law needs.** PARSE-008 first took 13 ms per case, because unbounded RapidCheck lists made about 30k-token expressions, too slow for CI at 10k. Precedence is local, so lists of at most 3 and chains of at most 12 operators find the same bugs: 10k cases now take 1.8 s.

**Laws:** PARSE-008 added at `Property`; PARSE-006 extended to every level pair. Mutations: Q1 to Q8 all caught, and KEEL-012's P1 to P21 re-run on the final parser, all caught (P12 stays equivalent).

## 2026-11-17: KEEL-012 parser: items, params, types, contracts, blocks
**Wave/slice:** W1 / S1.1 · **Author:** Tom Tarpey · **PR:** KEEL-012

**What:**
- **keel-syntax(7):** every production tagged with its wave, the W1 subset marked exactly; `use` moved to W1 (hello world needs it). keel-errors(7) P codes rewritten, **P0006 added**; keel-check(1) `--dump-ast`.
- **`keel_ast`:** tagged node structs in an arena, `as<T>()` checked downcasts, and one `walk()` traversal behind both `--dump-ast` and the laws.
- **`keel_parse`:** recursive descent for items and statements; **the whole binary-operator layer** (one precedence table, left/right/none/chain, P0005); basic recovery (one diagnostic per position, sync points, asserted progress); a nesting limit.
- **`examples/add.kl` written.** Four tickets and the PRD named it, but it did not exist. It and `hello.kl` parse cleanly (acceptance), with reviewed AST goldens.
- **Tests:** 16 unit test cases; PARSE-002/003/004 at 10k (run at 200k before merge) via a shared oracle; a parse fuzz target (146k inputs clean); a regress test per P code (P0003 as XFAIL for KEEL-017); `parse_manual_w1_examples` with a blindness canary.

**Why this way:**
- **The binary layer moved here from KEEL-013.** `add.kl` needs `a + b <= u64.MAX`, so 012 cannot pass without it, and a throwaway parser would be waste. KEEL-013 is re-scoped to prefix/postfix/`as`, with `basics.kl` as its acceptance test.
- **The parser never reads newlines itself.** Only continuing tokens ask for a break. My first version also checked operands and rejected the first token of every statement; `add.kl` caught it in one run.
- **`add.kl` uses `u64`.** Keel has no implicit conversions, so printing a `u32` needs `as` (KEEL-013).

**Learned:**
- **Run the laws far past the CI setting before merge.** PARSE-002 found one span bug after 5 499 cases and another only after 29 464. CI runs 10k for speed; pre-merge runs 200k.
- **A mutation run can be vacuous too.** I derived the parser's mutation runner from the lexer's, and a string replacement for the test regex silently matched nothing. All 19 mutants "survived" because the *lexer* tests were run. The runner now refuses to start unless the selected tests include ones for the mutated code. Same lesson as KEEL-010's manual check, one level up.
- **Don't delete a guard because a mutant survives; assert it.** Asserting the module loop's progress guard proved it unreachable (an equivalent mutant). The same assertion on the block loop *fired*, which exposed BUG-0015.
- **A tidy warning can be a design review.** `misc-no-recursion` asked "what bounds this recursion?", and the answer was "nothing" (BUG-0016). The fuzzer could never have found it at 4 KB inputs.
- **Test names must not contain `;`.** CMake splits on it, so doctest discovery registered a truncated name, which the ledger checker caught. A KEEL-003 test had the same latent problem.

**Laws:** PARSE-002, 003 and 004 at `Property`; PARSE-005, 006 and 007 at `Tested`; PARSE-001 (round-trip) stays `Stated` for KEEL-014. 20 mutations: 19 caught, 1 equivalent (P12, asserted unreachable).

## 2026-11-17: KEEL-011 newline statement termination
**Wave/slice:** W1 / S1.1 · **Author:** Tom Tarpey · **PR:** KEEL-011

**What:**
- **One implementation of the newline rule** in `keel_lex`: `continues_line(prev, next, innermost)`, `DelimTracker` and `statement_breaks(tokens)`. Only `keel_lex` reads `nl_before`, and a smoke test enforces that (NL-002).
- **`--dump-tokens` shows the decision:** `end` marks a newline that ends a statement, `nl` one that continues.
- **keel-lexical(7) NEWLINES rewritten.** Rule 3 now covers all clause keywords and `=`. The leading-operator pitfall is documented, along with why a body brace on its own line works.

**Why this way:**
- **Audit the manual against the rule before coding.** Running the three rules as written over all 169 manual blocks found 7 uses of `= expr` after contracts (including the NEWLINES example itself), 1 `by {`, and 1 non-Keel `...`. None of them could have parsed. Rule 3 was widened to clause keywords and `=`, all tokens that can never start a statement, so the change cannot join two real statements.
- **`{` is not in rule 3.** `x` followed by a newline and `{ … }` would silently become a struct literal. A body brace after contracts works anyway, because a statement-ending newline also ends the expression in progress.
- **The third parameter is the innermost delimiter, not a depth number.** `f({ a <newline> b })` needs to know a brace is innermost. A depth count cannot tell.
- **The ticket's law ("parser and fmt agree") is structural.** It's enforced by forbidding anyone else from reading `nl_before`. It needs no parser to exist yet.

**Learned:**
- **The manual is the best test corpus for a syntax rule.** The audit found a contradiction in the rule's own example within one run. It's now permanent (NL-003), and two mutations (N3, N13) are caught only by it and by the manual-example golden.
- **Write the oracle in a different vocabulary from the code.** The NL oracle uses spellings copied from the manual's prose, not the lexer's `Kind` lists, so a wrong table entry can't hide behind the same mistake. It caught 6 of 14 mutations.

**Laws:** NL-001 at `Property`; NL-002, NL-003 and NL-004 at `Tested`. 14 mutations, all caught.

## 2026-11-17: KEEL-010 lexer: tokens, literals, comments
**Wave/slice:** W1 / S1.1 · **Author:** Tom Tarpey · **PR:** KEEL-010

**What:**
- **keel-lexical(7) rewritten first** with every rule exact: source text (lone CR, control characters, BOM), comments, the wildcard `_`, integer grammar and its strictness, escapes per literal kind, the full operator list, and per-code recovery. keel-errors(7) L codes and keel-check(1) `--dump-tokens` were updated to match.
- **`keel_lex`:** one pure `lex()` over X-macro tables, literal decoders sharing one escape parser with validation, and `dump()` for `--dump-tokens`. The lexer sets `nl_before`, which was a KEEL-011 subtask; the newline rule itself stays in KEEL-011.
- **Tests:**
  - 17 unit test cases.
  - Laws LEX-001/002/004/005 at 10k cases, with an independent oracle (`tests/harness/lex_oracle.h`) shared with a new lex fuzz target.
  - A golden test per error code, with exact positions.
  - A human-rendering golden and a token-dump golden.
  - A smoke test that lexes **all 169 ```keel blocks in the manual**.

**Why this way:**
- **The grammar audit came before the code.** Cross-checking keel-syntax(7)'s quoted terminals against the reserved list found `mut`, `assert` and `assume` used as keywords but not reserved, and five compound assignments missing from the operator list. All are fixed in the manual first.
- **`lex()` returns tokens, not `Result`.** With recovery, the tokens matter most when there are errors, so the parser can report more. The architecture doc records the change.
- **Strict integers** (no leading zeros, lowercase prefixes, `_` only between digits) each remove a way to misread a number. Every rule gets its own message, still under L0001, so keel-errors(7) keeps four L codes.
- **`-128i8` lexes.** Signed suffixes allow one past the maximum, and the type checker rejects a positive `128i8`. Otherwise the most common negative literal would be an error.
- **A run of bad characters is one error token and one diagnostic,** so `€€€` is one message, not three, and LEX-001 coverage still holds.

**Learned:**
- **A law written before the code finds the bug the code author doesn't see.** LEX-001 found BUG-0013 (`substr` clamping at end of file) in 3 random cases. I would not have written that unit test.
- **A check that can't see failures passes everything.** The manual-examples script first read a JSON field that doesn't exist, so it saw no diagnostics in any block. The one block tagged `fail:L0004` was the only reason it failed. Every vacuous-pass risk needs a canary like that, and that block is now a permanent part of the check.
- **Hand-counting columns for expected diagnostics is error-prone.** I got three of four files wrong, and each time the lexer was right. Write expectations, run, then *verify each mismatch by counting* before changing either side.

**Laws:** LEX-001, 002 and 004 raised to `Property`. LEX-003 is `Tested` through fuzz replay and nightly. LEX-005 added at `Property`; LEX-006, 007 and 008 added at `Tested`. 18 mutations, all caught.

## 2026-11-17: KEEL-009 fuzzing scaffolding
**Wave/slice:** W0 / S0.3 · **Author:** Tom Tarpey · **PR:** KEEL-009

**What:**
- **`fuzz` preset:** Clang, libFuzzer, ASan and UBSan. `-fsanitize=fuzzer-no-link` applies to all code, so coverage feedback comes from the libraries and not only the targets.
- **`keel_add_fuzzer(...)`** builds each target twice: a libFuzzer binary in the fuzz preset, and a corpus replayer everywhere else.
- **Two targets that assert laws.** `source_map` (the copy-me template) checks SUP-003 and SUP-004. `diag_render` checks DIAG-004 and DIAG-006.
- **`tools/ci/lane.sh fuzz <target> [s]`** and `.github/workflows/nightly.yml`, which fuzzes each target for 10 minutes and uploads crashes.
- **Triage procedure** added to BUGS_AND_MITIGATIONS, and Testing Strategy §8.

**Why this way:**
- **Replay in every build** is the important part. Fuzzing nightly finds a crash once; replaying `corpus/` and `regressions/` as smoke tests makes it a regression test on every PR, every compiler and every sanitizer. Without it, a nightly finding is just a notification.
- **Targets check laws, not just "no crash".** A renderer that leaks an escape byte doesn't crash. Only a law notices it.
- **The CI-003 time budget now depends on the trigger.** Workflows that gate pushes or PRs stay at 10 minutes; schedule-only workflows get 30. A mutation proves a PR job can't borrow the nightly budget.

**Learned:**
- **Planting a bug proves the pipeline end to end.** Leaking DEL (0x7F) was found within a few executions, minimized to one byte, and the committed regression failed against the bug and passed against the fix. That file stays as a permanent test.
- **A header's configuration is its library's usage requirement** (BUG-0012). Tidy's odd `sizeof(sizeof(...))` warning was the only sign that the fuzz targets compiled with assertions off. An undefined config macro is now a compile error, not a quiet 0.

**Laws:** FUZZ-001 added at `Tested`. SUP-003 and DIAG-006 gain fuzz replay as an extra enforcer.

## 2026-11-17: KEEL-008 living docs enforced in CI
**Wave/slice:** W0 / S0.4 · **Author:** Tom Tarpey · **PR:** KEEL-008

**What:**
- `tools/ci/check_living_docs.py` with lane `living` and CI job `living`, required through `ci-ok`.
- **Code changes need a DEVLOG entry**, with a dated heading and a `**Learned:**` line, or CI fails.
- **Doc-only changes** get a warning annotation.
- docs/05 gains "What CI enforces", which maps every Definition of Done item to the check that enforces it, or to "human judgement".

**Why this way:**
- **The ticket asked for a warning.** For code I made it an error, because the Definition of Done already says the devlog is mandatory, and a warning on a rule that is supposed to be absolute teaches people to ignore warnings.
- **Doc typos stay cheap.** A one-word fix should not need a journal entry.
- **The Learned line is checked.** The guide calls it the most valuable line. A check for "DEVLOG touched" alone would accept an empty edit.

**Learned:**
- **Test what a check counts, not just whether it fires.** The subtle bug (V5) is counting *context* lines from the diff: an existing old entry would satisfy the check forever. The scenario base deliberately contains a complete older entry, so that mutation dies.
- **Tools should fail with sentences, not stack traces.** An unknown base ref crashed the checker with a Python traceback. It now reports a clear error and exits 2, and a test covers it.

**Laws:** LIVING-001 added at `Tested`.

## 2026-11-17: KEEL-007 site pipeline and tested manual examples
**Wave/slice:** W0 / S0.4 · **Author:** Tom Tarpey · **PR:** KEEL-007

**What:**
- `tools/site/check_links.py` (pages and anchors) in the `site` lane.
- `tools/manual/extract_examples.py`, which turns tagged manual examples into ktest files.
- `KEEL_IMPLEMENTED_WAVE` gates which waves' examples run (label `manual`).
- 10 examples tagged across W1 to W4.
- `pages.yml` publishes the site on `main`.
- `check_workflow.py` now covers every workflow, not just `ci.yml`.

**Why this way:**
- **Tags are HTML comments above the fence**, not words in the fence line. I verified that the comment renders as nothing and that the code block stays intact on the site. GitHub behaves the same.
- **Examples carry their wave.** The manual describes the whole language, but the compiler arrives wave by wave. Each wave's exit is one line in `CMakeLists.txt`, and its examples then become tests. No example waits on a ticket number that later changes.
- **Gating lives in the extractor (`--max-wave`), not in CMake.** That way it is tested now by fixtures, rather than first exercised at W1.
- **The Pages job is the only place with write access**, and the guardrail checks that per job.

**Learned:**
- **A new workflow escapes the old guardrail.** `check_workflow.py` only read `ci.yml`, so `pages.yml`, the only workflow with write permissions, would have been unguarded. Guardrails should cover a *class* of file (every workflow), not a file name.
- **Validate cross-references at the boundary.** A `fail:V0999` typo in a manual tag would produce a test that can never pass for the right reason. The extractor checks codes against keel-errors(7).

**Laws:** SITE-001 and MANUAL-001 added at `Tested`. MANUAL-002 added at `Stated` (becomes `Tested` at W1 when `ctest -L manual` has tests). CI-004 widened to all workflows.

## 2026-11-17: KEEL-006 test conventions and an honest ledger
**Wave/slice:** W0 / S0.3 · **Author:** Tom Tarpey · **PR:** KEEL-006

**What:** The rest of KEEL-006, after its harness moved into KEEL-003.
- **`tests/smoke/ledger/check_ledger.py`** checks `living/ASSURANCE_LEDGER.md` against the code and the real ctest test list, as the smoke test `ledger_is_consistent`. Laws LEDGER-001 to LEDGER-006 cover unique IDs, valid levels, every `LAW` having a row at `Property` or higher, no `Property` claim without a `LAW`, every named test existing, and `Stated` exactly when nothing enforces it.
- **The conventions are written down** in Testing Strategy §2.1 and `tests/README.md`.
- **ktest:** rejects empty `-D` values.

**Why this way:**
- **The ledger is the project's claim about what is proven.** A hand-maintained table drifts, and drift here means overclaiming safety. Checking it against `ctest -N`, rather than a list kept beside it, means the ledger cannot name a test that does not exist.
- **The checker's negative fixtures are ktest files.** ktest earned trust in KEEL-005 through an independent self-test, so it can now judge other tools.

**Mutation check:** 7 planted bugs in the checker were all caught. **L7**, matching test names by substring, survived at first, because no fixture used a *fragment* of a real name. A lenient matcher would let a stale or truncated name in the ledger pass, so I added a fixture.

**Learned:**
- **The first real run found real drift (BUG-0011).** The DIAG-007 row, written in KEEL-005, named `color.ktest` and `json.ktest`. No such tests exist; the real names are `regress/diag/…`. Nobody would have noticed until someone went looking.
- **Latent infrastructure bugs wait for their first user (BUG-0010).** `%{python}` had been empty since KEEL-005, because `find_package(Python3)` came after the variable that used it. This ticket's tests were the first to use it. ktest now rejects empty `-D` values, so this class of bug fails loudly.
- **The matcher-leniency lesson generalizes:** for any checker, write the fixture that is *almost* right (a fragment, an off-by-one, a near-miss name), not just the obviously wrong one.

**Laws:** LEDGER-001 to LEDGER-006 added at `Tested`. The ledger now holds 54 laws, and the checker verifies that line itself.

**Wave 0 status:** KEEL-001 to KEEL-006 are done. Left in W0: KEEL-007 (site pipeline and manual example extraction), KEEL-008 (living docs and DoD automation), KEEL-009 (fuzzing scaffolding) and KEEL-050 (`keel --version`).

## 2026-11-17: KEEL-005 ktest regression runner
**Wave/slice:** W0 / S0.3 · **Author:** Tom Tarpey · **PR:** KEEL-005

**What:**
- **ktest(1)** is written first, then `tools/ktest`, a ~500-line C++ runner.
- **Directives:** `RUN`, `EXPECT-EXIT`, `EXPECT-OUT` / `EXPECT-OUT-FILE` (golden files), `EXPECT-CODE` (exact match against `--diag=json`), and `XFAIL` (must name a ticket, and an unexpected pass fails).
- **Substitutions:** `%s`, `%S`, `%t`, `%{name}` and `%%`.
- **Running:** parallel `-j` with path-ordered output, unified diffs, `--update`, and timeouts that kill the whole process group.
- **ctest:** every `.kl`/`.ktest` file under `tests/smoke/` or `tests/regress/` becomes its own ctest test.
- **Migration:** the KEEL-004 goldens moved to `tests/regress/diag/*.ktest`, and `compare_golden.cmake` was deleted.

**Why this way:**
- **Strict by default.** These cases are errors rather than silent passes, because each one is a way a test can quietly stop testing:
  - a file with no `RUN`
  - an unknown `EXPECT-*` key (a typo)
  - an undefined `%{name}`
  - an `XFAIL` without a ticket
  - an `EXPECT-CODE` test that produces an *extra* diagnostic
- **The self-test is not written in ktest.** A runner that always says PASS would happily approve ktest-format tests of itself, so an independent Python checker judges its verdicts.
- **`%t` is fresh, empty, and the working directory.** Captured output lives *beside* it, so tests can assert on `%t`'s contents.

**Mutation check:** 12 planted bugs in the runner were all caught. **K9** (sorting replaced by reversal) survived at first, because the checker happened to pass files in *reversed* order, and reversing them again produced sorted output (BUG-0008). The checker now uses a rotated order.

**Learned:**
- **The same lesson again (BUG-0005, BUG-0008):** a test input can line up with the bug. A reversed list hides a reversal bug, and a buffer that never changes hides a dangling pointer. The rule is now in `tests/README.md`: choose inputs that no plausible bug transforms into the expected answer.
- **Adding a field to an aggregate moves initializers.** Inserting `suffix` before `details` in `Report` would have put every error message into the suffix. `-Werror=missing-field-initializers` caught it at compile time, so new fields go last.
- **Run the commands you document.** The `ktest` command in `tests/README.md` failed for anyone typing it: a relative `-D` path is meaningless inside `%t`. ctest was green because it passes absolute paths (BUG-0009). This is now in the Definition of Done, and ktest prints a hint on exit 127.
- **clang-tidy's complexity check and our 60-line rule agree.** Splitting `evaluate` into `check_final`, `check_stdout` and `verdict`, with RAII cleanup for the temporary directory, removed an early-return path that would have leaked the directory when a substitution failed.

**Laws:** KTEST-001 to KTEST-003 added at `Tested`. DIAG-007 is now enforced by `regress/diag/*.ktest`.

**Next:** KEEL-006 remainder (ledger ID uniqueness check), KEEL-009 fuzzing scaffolding, or KEEL-050 `keel --version`, which will add `%{keel}` to `KEEL_KTEST_DEFS`.

## 2026-11-17: KEEL-004 diagnostics library
**Wave/slice:** W0 / S0.2 · **Author:** Tom Tarpey · **PR:** KEEL-004

**What:**
- **Manual first.** keel-diagnostics(5) is rewritten as the complete JSON contract, with `manual/keel-diagnostics.schema.json` (JSON Schema 2020-12).
- **`keel_diag`:**
  - one X-macro code table, with 54 codes generated from keel-errors(7)
  - `Diagnostic` with `with_*` builders
  - `DiagSink` and `CollectingSink`, with a total order and exact-duplicate removal
  - `JsonRenderer` (schema 1)
  - `HumanRenderer`, with colour as an option and the terminal-escape defence
  - `SeverityCounts`
- **Test infrastructure:** a diagnostics fixture tool, a golden-file runner (`KEEL_UPDATE_GOLDEN=1`), schema validation of real output, and nlohmann/json as an independent strict parser for the laws.

**Why this way:**
- **The manual is the spec, enforced.** The code table must match keel-errors(7) heading for heading (DIAG-003), and the JSON example in keel-diagnostics(5) is a byte-exact unit test.
- **Validate against the schema file itself.** Testing JSON with the renderer's own idea of the format would be circular. The schema and nlohmann/json are independent judges.
- **Total order plus dedup.** Parallel proof workers will report in any order, so output must not depend on it (DIAG-002).
- **Defuse terminal escapes.** A compiler prints text from untrusted source files. Without defusing, `keel check evil.kl` could rewrite your terminal title or clear the screen.

**Mutation check:** 11 planted bugs were all caught. D10 (escapes passed through) was caught *only* by a test written during this ticket's own review, after I noticed the defence had no test.

**Learned:**
- **A golden file freezes whatever you feed it.** The first human golden had the `-->` arrow pointing at a secondary label (BUG-0007). Every test passed because the golden was generated from the buggy output. Goldens must be **read**, not just generated.
- **ADR-0010 has a cost.** `-fno-rtti` libraries mixed with RTTI-enabled tests break UBSan's `vptr` check at link time (BUG-0006). The first virtual class in the codebase surfaced it. That check is now off, and every other UBSan check stays on.
- **A security property with no test isn't there.** The escape defence was written with the renderer, and the test came later. The order should have been the other way round.
- **Mutations that don't compile prove nothing.** Two of the first attempts failed to build under `-Werror` and briefly looked like kills. Only mutations that build count.

**Laws:** DIAG-001, 002, 004 and 005 at `Property` (10k). DIAG-003, DIAG-006 and DIAG-007 at `Tested`.

**Next:** KEEL-005 `ktest` (regression runner, generalizing `compare_golden.cmake`), or KEEL-050 `keel --version`.

## 2026-11-17: KEEL-003 support library
**Wave/slice:** W0 / S0.2 · **Author:** Tom Tarpey · **PR:** KEEL-003

**What:** `keel_support`, everything in `keel/support.h`:
- `KEEL_ASSERT` and `KEEL_UNREACHABLE`
- `Id<Tag>` (`FileId`, `Symbol`)
- `Arena`, a bump allocator for trivially destructible types only
- `Interner`
- `Span` (12 bytes)
- `SourceMap`, with lazy, `call_once`-guarded line tables and columns counted in UTF-8 characters
- `Result<T, E>`, plus `Unit` and `err()`

Also a minimal test harness: doctest and RapidCheck fetched at pinned commits, `keel_add_tests()`, and `LAW(id, text, property)`, with every case registered in ctest under the labels `unit` and `prop`.

**Why this way:**
- **Arena types must be trivially destructible, enforced by a concept.** A destructor list would cost memory and time on every node and would hide leaks. A compile error is cheaper (architecture/01 §1.1).
- **Line-start columns.** A line start always counts as a column, even if its first byte is a stray continuation byte. Without that rule, `offset(line_col(o)) == o` cannot hold for invalid UTF-8, and the lexer must survive invalid UTF-8.
- **SUP-010 checks symbols, not flags.** Flags can be dropped by accident in a CMake refactor, but `_ZTI` and `__cxa_throw` in an archive cannot hide.

**Mutation check:** 11 planted bugs were all caught. Initially one survived: **M5**, an interner storing a view of the *caller's* buffer, which is a dangling-pointer bug. No test changed the caller's string after interning. SUP-001 now does (BUG-0005).

**Learned:**
- A law can be true and still not test anything. SUP-001 `str(intern(s)) == s` passed against a dangling implementation, because the caller's buffer happened to be alive and unchanged. **Laws must vary the conditions an implementation might rely on**, such as lifetimes, aliasing and growth.
- `ctest` fails every aborted process *before* looking at its output, so "must abort with message X" needs a wrapper (`tests/smoke/core/expect_abort.cmake`). Our first abort tests could never have passed.
- GCC's `-Wnull-dereference` is optimizer-dependent and fires inside libstdc++ at `-O3`, so it is now Clang-only (BUG-0004). The `linux-gcc-release` CI job exists for this kind of thing.
- **Ticket graph bug:** KEEL-003 needed a harness that KEEL-006 provides, but KEEL-006 depended on KEEL-003. The fix was to move the harness into KEEL-003. Next time, check that acceptance criteria only need tools from earlier tickets.

**Laws:** SUP-001 to SUP-009 moved from `Stated` to `Property` (10k cases). SUP-010 added at `Tested`.

**Next:** KEEL-004 `diag/` (diagnostics engine, JSON schema v1), or KEEL-005 `ktest`.

## 2026-11-17: KEEL-002 CI pipeline
**Wave/slice:** W0 / S0.1 · **Author:** Tom Tarpey · **PR:** KEEL-002

**What:** a GitHub Actions workflow with these jobs:
- five build+test legs: linux gcc dev, linux clang dev, linux gcc release, linux clang asan-ubsan, and macOS clang dev on the newest Z3
- `format`
- `site`
- a single gate job, `ci-ok`

All logic lives in `tools/ci/lane.sh`. `tools/ci/protect-main.sh` makes `ci-ok` the only required check. There are three new smoke tests:
- `ci_workflow_guardrails`: laws CI-001 to CI-005
- `ci_gate_blocks_unless_all_green`: law CI-006
- `z3_found_via_config_package`: BUG-0003

**Why this way (ADR-0013):**
- **YAML only provisions.** Logic in the workflow file cannot be run locally, and that is where "works on my machine" comes from.
- **One required check.** Protection that lists job names stops protecting when a job is renamed.
- **ccache, not cached build trees.** A restored build tree can hide configuration bugs.
- **No third-party actions.** A proof-carrying language's own pipeline should keep its supply chain short.

**Mutation check:** seven deliberate breakages were all caught:
1. a failing test
2. a misformatted file
3. a job dropped from the gate
4. logic moved into YAML
5. a gate that accepts `skipped`
6. a Z3 pin mismatch in strict mode
7. a third-party action

**Learned:**
- The test you can't run is the one that breaks. The Homebrew branch of `FindZ3` had never executed, and it was broken (BUG-0003). Simulating a config-package install with a fake `Z3Config.cmake` found the bug in minutes. A CI job that has never run should be treated as untested code.
- `if: always()` alone is not a gate. Without the explicit "everything is `success`" check, a cancelled or skipped dependency would let `ci-ok` pass.
- macOS still ships bash 3.2: no `mapfile`, and empty arrays break under `set -u`. CI scripts are written for 3.2.

**Not yet verified (needs the GitHub repo):** real CI wall time, the macOS runner end to end, `actionlint` (its download was blocked here), and branch protection itself. Record these on the first push.

**Laws:** CI-001 to CI-006 and BUILD-002 added at level `Tested`.

**Next:** push to GitHub, run `tools/ci/protect-main.sh`, and record the timings. Then KEEL-050 `keel --version` (closes the deferred smoke item) or KEEL-003 `support/`.

## 2026-11-17: KEEL-001 repository skeleton and CMake presets
**Wave/slice:** W0 / S0.1 · **Author:** Tom Tarpey · **PR:** KEEL-001

**What:** C++20 CMake superbuild with 18 static libraries (`keel_support` … `keel_lsp`), one per box in the architecture diagram, each with a single public header. It has presets for `dev`, `release`, `asan-ubsan` and `coverage`, a `FindZ3` module, `.clang-tidy`, and 6 smoke tests.

**Why this way:**
- **The diagram is data.** `cmake/KeelLayers.cmake` holds the diagram's edges one-for-one, and the allowed dependencies are their transitive closure. Configure rejects anything else.
- **The probe compiles in the library's own environment.** The upward-include test is built with `keel_lex`'s own include path and link set, not as a consumer of it.
- **Z3 version is detected by running it.** `Z3_get_version()` runs at configure time, because the pip wheel has no version header.

**Mutation check:** before trusting the layering tests, four deliberate violations were introduced, and all four are now caught:
1. a disallowed dependency declared through `keel_add_library` (configure error)
2. a raw `target_link_libraries(keel_lex PRIVATE keel_proof)` (smoke test)
3. an upward edge in the layer table (acyclicity test)
4. a header that is not self-contained (build error)

Mutation 2 initially **survived**, which is BUG-0002.

**Learned:**
- A layering test that compiles *as a consumer* of a library proves nothing about the library itself. Test from inside the thing you are protecting.
- `cmake -P` scripts start with no policies, so every script entry point needs `cmake_minimum_required` (BUG-0001).
- A strict Z3 pin makes onboarding painful: Ubuntu 24.04 ships 4.8.12 and Homebrew ships the latest. So ADR-0012 sets a minimum version locally and a strict pin in CI.
- The diagram was missing `proof --> diag`. The proof engine reports diagnostics, so it needs that edge. Encoding the diagram as data surfaced this on day one.

**Laws:** LAYER-001, LAYER-002 and LAYER-003 added at level `Tested` (smoke tests + mutation). BUILD-001 (Z3 loads at run time) added.

**Environment note:** the `asan-ubsan` preset needs Clang's sanitizer runtime (`libclang-rt-18-dev` on Ubuntu). This is now documented in Engineering Standards §3a.

**Next:** KEEL-002 CI pipeline (set `KEEL_STRICT_Z3=ON`, run all four presets), then KEEL-050 `keel --version`.

## 2026-11-17: Design baseline
**Wave/slice:** pre-W0 · **Author:** Tom Tarpey · **PR:** initial import

**What:** Created the full design baseline:

- problem statement and principles
- architecture with 14 subsystem docs and Mermaid diagrams
- 11 ADRs
- PRD with 11 epics, 37 slices and 9 waves
- 96 tickets with subtasks
- testing strategy and living documents
- man-page manual
- example programs
- static docs site

**Why this way:** Manual-first (ADR-0009). Behaviour is designed in prose, where changes are cheap, before any C++ is written.

**Key decisions:**

- C++20 stage 0 (ADR-0001)
- Z3 behind `ISolver` (ADR-0002)
- emit C11 (ADR-0003)
- second-class references (ADR-0004)
- proofs as the primary test (ADR-0005)
- math arithmetic in specs (ADR-0011)

**Learned:** Second-class references remove the need for lifetimes *and* separation logic. The rest of the design follows from that one decision. Proofs can land in Wave 1 because the W1 subset (integers, `if`, calls) needs only straight-line WP.

**Laws:** 22 laws stated in the [Assurance Ledger](ASSURANCE_LEDGER.md), all at level `Stated`.

**Next:** W0. KEEL-001 repo skeleton, KEEL-002 CI, KEEL-050 `keel --version`.
