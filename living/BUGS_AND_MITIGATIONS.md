---
title: Bugs and Mitigations
section: living
summary: Every non-trivial bug, its root cause, fix, regression test, and the law that would have caught it.
---

# Bugs and Mitigations

Format and severity scale are in [Living Documents](../docs/05-living-documents.md#bugs_and_mitigations-entry-format).

> **S0 (soundness) bugs stop the line.** Nothing else merges until the fix and its regression test are in, and a DEVLOG entry explains the class of bug.

## Open

### BUG-0074: a contract that calls an exec function gives the caller nothing about that call
- **Found:** 2026-11-29, in KEEL-128, proving std.intern · **Severity:** S3 (a true contract cannot be used; nothing false is proven; present before KEEL-128)
- **Symptom:** after `match b.push_str(a, s) { Ok(_) => ... }`, nothing is known of `b.view()`, though push_str ensures `result.is_ok() ==> self.view() == old(self.view()) + seq.of(s)`. The same holds for `Vec.push` and every contract that uses `is_ok()` or `is_err()`.
- **Root cause:** inside the callee's contract, `result.is_ok()` is a call of another exec function. The caller gets a term for its value, `is_ok(r)`, but not is_ok's own `ensures` at `r`, so `is_ok(r)` is unknown.
- **Mitigation:** call it in the code after the call: `let r = b.push_str(a, s); let _ = r.is_ok(); let _ = r.is_err()`. That call's `ensures` then joins the proof. std.str and std.intern do this, and keel-proving(7) QUANTIFIERS says so.
- **Next step:** when a callee's contract mentions a call, assume that call's `ensures` at its arguments in the caller, as for any call. An expression-bodied function such as `is_ok` could unfold instead.

### BUG-0073: std.slice.sort runs 4 to 6% slower than the same heap sort in C, by block layout
- **Found:** 2026-11-29, splitting BUG-0072 · **Severity:** S3 (a performance gate fails some runs; the instruction gate passes at 1.022)
- **Symptom:** with both sides padded against the JCC erratum, sort runs 1.045 to 1.058 times its C in CPU time, so the bench lane fails it in some runs and passes it in others. Across other layouts (`-falign-loops=32`, `-O3`, `-fno-reorder-blocks`) it ranges from 1.011 to 1.049.
- **Root cause:** the hot loop, `sift_down`, compiles to the same instructions on both sides, but gcc places its blocks differently. In C the swap block sits before the loop's head and falls into it. In Keel it sits after the `ret`, and each iteration ends with a backward `jmp`: one more instruction per step, 2% in all. The loop's form isn't the cause, since rewriting keel's `for (;;) { if (!c) break; …}` as `while (c)` gives the same layout. The difference is in the code around the loop, which drives gcc's estimate of the branch odds: the comparison goes through `cmp` and an `Ordering`, and `larger_child` has a different shape.
- **Mitigation:** none; the instruction gate holds.
- **Next step:** find the source shape that gives gcc C's layout. One candidate is cgen lowering `x.cmp(&y) != Less` on integers to `x >= y`, which it could do generally for the built-in `Ord` impls. Failing that, decide whether the CPU-time gate should allow for layout, for example by taking the best of several layouts.

### BUG-0067: a program named `c` cannot be built: its binary would be the C directory
- **Found:** 2026-11-28, in KEEL-111, reducing BUG-0066 · **Severity:** S3 (a build error for one program name, with a clear message; since KEEL-054)
- **Symptom:** `keel build c.kl` writes the generated C into `.keel/build/c/` and then asks the C compiler for the binary `.keel/build/c`, which is that directory. The link fails with "cannot open output file .keel/build/c: Is a directory", reported as C0001, "a bug in keel".
- **Root cause:** the C directory and the binaries share `.keel/build/`, and `c` is a valid program name.
- **Mitigation:** none needed in the repository: no package or example is called `c`.
- **Fix:** open. Name the C directory something no program can be called (`c.d/`, which has a dot, or `.c/`). The goldens and tests that read `.keel/build/c/` move with it (ten files).

### BUG-0063: a struct's invariant is not known for a value from a payload, or across a loop
- **Found:** 2026-11-26, in KEEL-095, proving std.map's `grow` · **Severity:** S3 (incompleteness: a true fact is not known, nothing false is proven; since KEEL-040)
- **Symptom:** the invariant of a struct value is assumed for `self` in its methods, and after a method on it returns. It is not known for a value taken out of an enum payload (`Ok(fresh) => ...` with `fresh` a `HashMap`), or for a `var` of the struct's type that a loop assigns. In `grow`, `b.used == b.view().len` failed to prove inside the loop that fills the new table, and so did `b`'s whole invariant after it.
- **Mitigation:** std.map names its invariant, `table(slots, used, filled)`. `with_slots` ensures it for the map it returns, and `grow`'s loop carries it as a loop invariant. No soundness question: the invariant is still proven wherever such a value is built.
- **Next step:** assume a struct's invariant wherever the prover meets one of its values: a pattern binding, a havocked variable, a field read. Open.

### BUG-0062: Z3 through keel's API gives up on queries the z3 binary proves from the same text
- **Found:** 2026-11-26, in KEEL-095, proving std.map's `keeps_homed` · **Severity:** S3 (incompleteness, and `--smt-out` does not reproduce the failure; since KEEL-039)
- **Symptom:** one lemma's obligation was V0011 every time (2,013 ms, the 2 s timeout). The `.smt2` that `--smt-out` wrote for it was `unsat` in 0.03 s, both with the z3 4.13.4 binary and through Python's API from the parsed file, under four seeds. keel links the same z3 4.13.4. The query held `%` by a symbolic table size (`k.hash() % n`), which unfolds to nonlinear `div`. So the solver's search differs between keel's terms and the parsed text, though they print the same.
- **Mitigation:** `num.rem(x, n)` (std.num(3)) is `%` under a name that other modules see only as a name. std.map's homes use it, so its proofs stay linear. Each full slot also records its key's home, so the probe-path proofs need no `%` at all.
- **Next step:** find what the API path builds differently: the order of declarations, `Z3_mk_fresh_const` for binders, or the parser's own simplification. Then add a replay check that fails when keel's verdict is weaker than the binary's. Open.

### BUG-0060: keel fmt does not break a long `if` chain at its branches
- **Found:** 2026-11-26, in KEEL-093, formatting std/str.kl · **Severity:** S3 (readability only: the output is canonical and means the same; since KEEL-100)
- **Symptom:** a value-position `if`/`else if` chain whose branches are single expressions is printed on one line, however long. Past 100 columns it breaks inside the conditions (`b >= 0xC2 &&` / `b <= 0xDF { 2 }`) or inside call arguments (`width(` / `s[i]` / `)`), never at `else if`. std.str's `decode` came out 260 columns wide.
- **Root cause:** keel fmt's layout fits a branch block onto its `if` line when the block is one expression. Its line breaking (KEEL-100) breaks at the deepest operators and arguments, and has no rule for breaking an expression `if` at its `else`s.
- **Mitigation:** std.str writes such definitions as a `match` (one arm per line) or as a block of statements. keel-fmt(1)'s layout tests still pass: the output is valid and canonical, just hard to read.
- **Fix:** open. An expression `if` that does not fit should put each `{ branch }` on its own lines, as statement-position `if`s are printed. For KEEL-100's follow-up, with a law that no line keel fmt writes is longer than 100 columns unless one token is.

## Fixed

### BUG-0085: two generic instances over same-named types from different modules got one C name
- **Found:** 2026-12-10, in KEEL-137, building keelc with borrows.kl · **Severity:** S2 (a valid program did not build: C0001, the C compiler rejected the generated C; nothing wrong was ever run)
- **Symptom:** keelc had a private `struct Reported` in moves.kl and another in borrows.kl, each in a `Vec`. `keel build` failed with C0001: `conflicting types for keel_keelc_std__vec__Vec__push___Reported__SysAlloc_`, once for each of `push`, `get`, `len` and `new`.
- **Root cause:** cgen's `mangled()` appended a function's `instance`, which spells its type arguments as the type table names them: a struct by its bare name, without its module. The struct types themselves are mangled with their module (`Vec_moves__Reported`, `Vec_borrows__Reported`), so the two instances had different C types and one C name.
- **Fix:** lowering keeps an instance's type arguments as types (`hir::Function::instance_args`), and cgen names the instance by their C spellings, the ones its type names use: `<Reported, SysAlloc>` in moves.kl is `___moves__Reported__std__alloc__SysAlloc_`. An instance whose arguments are scalars or the root module's non-generic types keeps its name (`___u32_`); one over a reference, another module's type or a generic's instance (`&u8`, `Option<u32>`) is renamed. No golden file holds such a name. The `Conflict` workaround in keelc's borrows.kl (KEEL-137) can go back to `Reported`.
- **Regression test:** `regress/modules/bug-0085-same-name-instances.ktest`: a package of two modules, each with a private `Reported` of a different layout in a `Vec` (new, push, get, len), built and run.

### BUG-0084: keelc's resolver reported N0002 for a `use` repeated inside a trait or impl
- **Found:** 2026-12-05, in KEEL-138, by `selfhost/resolve-diff.ktest` once the fuzz seeds grew: random edit 189 of seed 113 now landed on a program with `use std` repeated inside a trait · **Severity:** S3 (keelc only, which compiles nothing yet; a wrong diagnostic on a program that has syntax errors anyway; since KEEL-113)
- **Symptom:** `keelc resolve` of `trait S { use std  use std }` said "`std` is defined twice"; `keel check` says nothing.
- **Root cause:** the C++ resolver defines a `use` inside a trait or impl but binds it in no scope (`named()` binds only at the top level). keelc's `declare_use` always bound it in the module's scope.
- **Fix:** `declare_use` takes `top` from `declare_item`, as every other kind of item does.
- **Regression test:** the first of lexdiff.py's RESOLVE_EDGES, a `use` twice in a trait and twice in an impl, checked by the resolve, check and HIR diffs.

### BUG-0083: `keel check --dump-hir` stopped with an internal error on a test block or `const _ = assert(...)`
- **Found:** 2026-12-05, in KEEL-138, writing fixed inputs for the HIR differential · **Severity:** S2 (an internal compiler error in a debugging option on ordinary programs; since KEEL-060)
- **Symptom:** a program with a `test "name" { }` block, or a static assertion, made `keel check --dump-hir` report "internal compiler error: ... symbol from another interner?" instead of printing the HIR.
- **Root cause:** the dump printed each function's and const's name, and neither has one: a test block keeps its string apart (`test_name`), and a static assertion's name is invalid.
- **Fix:** the dump prints a test as `fn test "name"` and an unnamed const as `const _`. keelc's dump does the same.
- **Regression test:** `regress/hir/bug-0083-unnamed.ktest`, and both forms among the HIR differential's fixed inputs (lexdiff.py HIR_EDGES).

### BUG-0082: `keel check --dump-hir` threw on inline asm
- **Found:** 2026-12-05, in KEEL-138, reading the dump's table of node names · **Severity:** S2 (a crash in a debugging option on a trusted program; since KEEL-082)
- **Symptom:** `keel check --dump-hir` of a program with `asm(...)` aborted with `std::out_of_range` (`array::at: __n (which is 26) >= _Nm (which is 26)`).
- **Root cause:** the dump names each expression kind from a table of 26, and KEEL-082 added a 27th kind, `Asm`, without a name.
- **Fix:** the table has `asm`, and a static assertion ties its size to the last kind, so a new kind cannot be missed again.
- **Regression test:** `regress/hir/bug-0082-asm.ktest`.

### BUG-0077: heavy run tests fail once in a full preset run, and pass on the rerun
- **Found:** 2026-11-29, in KEEL-128's presets · **Severity:** S3 (a test failure under load; the code was right)
- **Symptom:** in `/tmp/clangdev`'s full `ctest -j3`, `run/intern.kl` failed after 52 s. The log was overwritten by the rerun, which passed, so the failing step isn't known.
- **What was checked:** the test passed alone, and three copies of its matrix passed at once under the clang build. Its 817 obligations prove under 8 solver seeds; the slowest takes 0.38 s against a 2 s limit.
- **Again, 2026-11-30 (KEEL-132's presets):** `run/intern.kl` in the asan-ubsan preset (after 109 s) and `selfhost/lex-diff.ktest` in the clang preset, each once in a full `ctest -j3` and each passing on the rerun. Both prove a large program and then run it. Seven such tests together at `-j4` under the clang build all passed, so the failure is not simply load.
- **Suspected cause:** a proof timing out at a moment of load, since each such test proves std.intern, std.map and std.str, or keelc, in full before building. Not confirmed: no failing log was kept.
- **Mitigation:** the presets script now copies ctest's `LastTest.log` before it reruns the failures, so the next occurrence keeps its error.
- **Again, 2026-12-01 (KEEL-113's presets):** `run/intern.kl` in the clang preset (after 61 s) and `run/map-owned.kl` in the asan-ubsan preset (after 182 s), each among the first tests started in a full `ctest -j3`, each passing on the rerun. Five of the heaviest tests together at `-j4` under the clang build passed. The copied `LastTest.log` held only its header, so again no error was kept: the mitigation above did not work.
- **Mitigation, second try:** the presets scripts run the full suite with `--output-on-failure`, so a failing test's output is in the run's own log, whatever ctest writes elsewhere.
- **Cause, found 2026-12-03 (KEEL-136's presets):** the release preset's full `ctest -j3` failed `selfhost/build-keelc`, and this time the log was kept: 31 obligations of keelc, std.intern and the lexer reported V0011, "solver gave up (timeout)". The limit is 2 s of wall-clock time per obligation by default, and three tests each proving with two workers on two cores take that from the largest functions. Each passed on the rerun, which ran alone.
- **Fix:** keelc's keel.toml gives its proofs 10 s each, and `tests/run/run_matrix.sh` passes `--timeout=10000`, as the proof corpus tests already did. A proof that needs more than 10 s alone is still a failure.
- **Regression test:** none can force the load; the presets' full runs are the check.

### BUG-0081: `map.x` (a member of seq, set or map that is not a call) stopped `keel check` with an internal error
- **Found:** 2026-12-03, in KEEL-136, by the differential between keelc's checker and the C++ one: one of 3000 random edits (seed 2), where `map.empty()` had lost its `e` · **Severity:** S1 (an internal compiler error on a one-line program; since KEEL-096)
- **Symptom:** `let x = map.nope` (or `seq.len`, `set.empty` without its call) stopped `keel check` with "internal compiler error: FileId from another SourceMap?". typedump showed why: a T0001 "`map` takes 2 type arguments, found 0" with no place, before the T0004 that says what is wrong.
- **Root cause:** `type_member`, which handles `u8.MAX` and the like, lowers the built-in type it names, and passed no place, as no built-in type it was written for takes type arguments. `seq`, `set` and `map` do, so lowering one without them reported T0001 at an empty span, which the renderer could not place.
- **Fix:** `type_member` does not lower `seq`, `set` or `map` (it has no members of theirs to give): their member is T0004 alone, at the member. keelc's checker does the same, and its dump prints a diagnostic without a module as typedump does (`- lo hi`).
- **Regression test:** `regress/types/bug-0081-spec-type-member.kl` (three T0004s, nothing else), and the same program among `selfhost/check-diff.ktest`'s fixed inputs.

### BUG-0080: an impl of a trait with an error in its declaration crashed the checker
- **Found:** 2026-12-03, in KEEL-136, by the differential between keelc's checker and the C++ one: 2 of 2000 random edits crashed typedump and `keel check` · **Severity:** S1 (a crash on a short program with a syntax error; since KEEL-028)
- **Symptom:** `trait Shape { fn sides(Self&self) -> u8 }` with `impl Shape for Square { ... }` stopped `keel check` with `unordered_map::at` (an uncaught `std::out_of_range`) in assertion and release builds alike, or a segmentation fault, instead of reporting P0002.
- **Root cause:** an item with errors of its own is not declared, so such a trait is not in the checker's trait table. `trait_impl` checked an impl's trait for every other mistake, then read the table with `.at` for the trait's methods.
- **Fix:** `trait_impl` looks the trait up, and an impl of a trait that was never declared has its members skipped, as for an impl already reported: the trait's own error is the one reported. keelc's checker does the same.
- **Regression test:** `regress/types/bug-0080-impl-of-broken-trait.kl` (P0002 alone, exit 1), and the same program among `selfhost/check-diff.ktest`'s fixed inputs (lexdiff.py CHECK_EDGES).

### BUG-0079: a path on through a name defined twice in another module crashed the resolver
- **Found:** 2026-12-01, in KEEL-113, porting the resolver to Keel: keelc's version must prove every read of its definition table in range, and this path had no definition to read · **Severity:** S1 (an internal error in assertion builds and an out-of-range read in release ones, on a short program; since KEEL-025)
- **Symptom:** in a package whose module `shapes` defines `D` twice, `fn f(v: shapes.D.A)` or the pattern `shapes.D.A` in another module stopped `keel check` with "DefId out of range". A release build read past the end of the table and went on.
- **Root cause:** `member` returns "no definition" for a name defined twice in the module it searches, since N0002 already said so, and `resolve_path`'s caller handled that. `module_path`, the rest of a path after a module's name, asked that non-definition whether it was an enum when the path went on. Expressions take another route (`field`), which checked, so `shapes.D.A` as a value was fine.
- **Fix:** `module_path` records the use as one of a name defined twice and stops, as `resolve_path` does for a local name defined twice.
- **Regression test:** `regress/modules/bug-0079-twice-path.ktest` (a type and a pattern, N0002 once and no internal error), and a program in `selfhost/resolve-diff.ktest`'s std of its own, which keelc resolves the same way.

### BUG-0078: a bounded struct's field of another bounded type was refused
- **Found:** 2026-11-30, in KEEL-132, giving std.map an index of type `Table<K, usize>` · **Severity:** S2 (a valid program was refused with T0001; present since KEEL-095)
- **Symptom:** `struct Outer<K: Tr> { i: Inner<K> }`, with `struct Inner<K: Tr>`, was T0001: "`K` is not `Tr`, which `Inner`'s `K` needs". The same held for an enum's payloads.
- **Root cause:** a type argument's bounds are checked in the bounds in scope where it was written (`PendingBound::context`). While a struct's fields and an enum's payloads were lowered, those were whatever was left over, not the struct's or enum's own.
- **Fix:** `struct_signature` and `enum_signature` put the type's own bounds in scope while lowering its fields and payloads, and restore what was there after.
- **Regression test:** `regress/types/bug-0078-field-bounds.kl`: bounded fields and payloads in bounded types are accepted, the same in unbounded types refused, at the right places.

### BUG-0076: `==` on two strs did not compile
- **Found:** 2026-11-29, in KEEL-128, running std.intern · **Severity:** S2 (a valid program failed to build, with C0001 "a bug in keel"; present before KEEL-128)
- **Symptom:** `if a == "x" { ... }` on two strs was proven, then the C compiler rejected the generated C: `invalid operands to binary ==`.
- **Root cause:** cgen compiled `==` and `!=` on any non-enum to C's `==`, and a `str` is a struct in C (a pointer and a length).
- **Fix:** on `str`, cgen calls `keel_str_eq`, a new inline function in keel_rt.h: the same length and the same bytes, by a loop, since no libc is assumed.
- **Regression test:** `regress/cgen/bug-0076-str-eq.ktest`; `run/intern.kl` compares texts with `==` and `!=` on every compiler and sanitizer.

### BUG-0075: a match in tail position on a call returning an owning enum used an undeclared drop flag
- **Found:** 2026-11-29, in KEEL-128, running std.intern(3)'s example · **Severity:** S2 (a valid program failed to build, with C0001; present before KEEL-128)
- **Symptom:** `match make() { Ok(h) => { var g = h ... } Err(_) => ... }` as a block's last expression, where `make` returns an enum that may own a value an arm moves out, generated C that set the subject's drop flag `t_N` without declaring it.
- **Root cause:** drops.cpp declares a statement's temporaries' flags before the statement (`stmt`). A block's value is not a statement: its temporaries' scope was closed by `close`, which dropped them but never declared their flags.
- **Fix:** `close` declares the flags of the temporaries of every scope it closes, before the value runs, as `stmt` does.
- **Regression test:** `regress/own/bug-0075-tail-match-flag.ktest`: as a function's body and as a block's value, and each value dropped once.

### BUG-0072: on this machine, the parse benchmark ran 9% over its C in CPU time: the JCC erratum
- **Found:** 2026-11-28, by `tools/ci/lane.sh bench` at the end of KEEL-112 · **Severity:** S3 (a performance gate failed; the instruction gate passed)
- **Symptom:** parse ran 1.084 to 1.099 times its C in CPU time, in every run, across reboots. Its instructions were at 0.929, exactly as in the 2026-11-26 run that passed on time. Sort was over too, at 1.05 to 1.09.
- **Root cause:**
  - **Not the code, not the work:** cachegrind showed the same cache misses on both sides, and the same branch mispredictions for sort; the compiler from before BUG-0070 gave the same times.
  - **The machine's microcode:** an Intel Xeon whose JCC-erratum microcode slows jumps that cross or end on a 32-byte boundary.
  - **The jump:** Keel's sort has a backward `jmp` that ends exactly at one (0x13bd to 0x13c0), and Keel's parse has jumps in such places too.

  The session's machine has been one of these since the reboots. C's builds happened to have their hot jumps elsewhere.
- **Fix:** on x86-64, `bench/run.py` builds both sides with `-Wa,-mbranches-within-32B-boundaries` for time runs, when the assembler accepts it, and records it as `cflags` (`--no-jcc-pad` turns it off). Parse went from 1.099 to 0.996, and the other benchmarks to 0.98 to 1.02. Users' builds are unchanged, as the project lead decided. Sort keeps a smaller gap of its own, split off as BUG-0073.
- **Regression test:** the bench lane's time gate; `bench/checksums` still builds every program.

### BUG-0071: the parser overflowed its stack on deep types, type arguments, patterns and nested impls
- **Found:** 2026-11-28, in KEEL-112, porting the parser to Keel: keelc's version must prove that every recursion ends, and three of the C++ recursions had nothing to bound them · **Severity:** S1 (a segfault in the compiler on a one-line program; PARSE-003 says every input gives a tree; since KEEL-012 for types, W3 for patterns and impls)
- **Symptom:** `keel check` crashed (exit 139) on any of:
  - `fn f(x: & & & … u8) {}` with 100 000 `&`;
  - `Option<Option<…>>` 100 000 deep;
  - a match arm `A(A(…))` 100 000 deep;
  - 100 000 lines of ` impl A {` or ` trait A {`, indented so that none closes the one before.
- **Root cause:** the nesting limit (P0006, 256 levels) was checked in expressions, prefix operators, blocks and `if` chains. `type()`, `pattern()` and the item loops of impls and traits recurse without passing through any of them. The fuzzer mutates real files and never built such a nest.
- **Fix:** each of the three counts a level and checks the limit, as blocks do. Over the limit it reports P0006 once and skips the over-deep region, so the enclosing levels unwind without more errors. An impl's or trait's body counts as one level, the way a block's does. Below the limit nothing changes: every repository and fuzz-corpus file parses as before, as the old binary showed on 13,386 runs.
- **Regression test:** `regress/parse/bug-0071-deep.ktest` (all five inputs give exactly one P0006), the deep-nesting edges of `tools/selfhost/lexdiff.py`, and mutations B1, B2 and B4 of KEEL-112. B3, dropping the impl's own check, is equivalent: the impl's header type is checked at the same depth before its body, so that check always fires first. keelc's parser has the same limits, and proves that it terminates.

### BUG-0070: the hashmap benchmark executed 12.7% more instructions than its C, over the 5% gate
- **Found:** 2026-11-28, by `tools/ci/lane.sh bench` at the end of KEEL-111 · **Severity:** S3 (a performance gate failed; CPU time was within it at 1.012; since KEEL-095)
- **Symptom:** hashmap ran 1,246M instructions in Keel and 1,105M in C, a ratio of 1.127 against BENCH-002's 1.05. Nearly all of the gap was in std.map's `find`, at 797M against C's 688M.
- **Root cause:** two things in how cgen lowers `match`, both visible in the probe loop's machine code:
  - it tested the last arm's tag even though T0005 makes that arm the only one left: two instructions per full slot, `cmp $2` and a branch to `keel_unreachable()`;
  - it copied `*self.slots.get(p)` before testing it, so the C compiler loaded the key on every probe, Empty ones included, not just in the arm that binds it.

  It was missed because `bench/history.json` had hashmap's instructions only from before KEEL-095's last changes. Instructions were not measured again after them.
- **Fix:** both are in docs/architecture/09-codegen.md section 10.
  - An unguarded last arm is the untested default. T0005 counts the unguarded arms only, so a value no earlier arm took matches that arm.
  - `match *r` and `match r`, for a reference `r` and no guards, read through `r` instead of copying `*r`. With no guard, the program runs no code between the first test and the last binding.

  Hashmap is now 1,133M against 1,105M (1.026), and the instructions run is recorded. The other benchmarks are unchanged.
- **Regression test:** `run/match-codegen.kl` on the whole matrix; `cgen/match: a subject behind a reference is read through it, unless an arm has a guard`; the updated `regress/cgen/shapes.ktest` and `cgen/match: an if-chain on a copy…`; and the bench lane's instruction gate. Mutations M1 to M6 are all caught.

### BUG-0069: smt-replay/must_pass failed on a loaded machine: keel's timeout, not a wrong query
- **Found:** 2026-11-28, in KEEL-111's preset run (dev, `ctest -j3`): one failure in 8 s, then it passed on its own rerun · **Severity:** S4 (a flaky test; nothing wrong in keel; since KEEL-039)
- **Symptom:** "keel says unknown, z3 says unsat" for `bitvector.kl`'s `mask_is_remainder`. It reproduced with eight replays at once on two cores: 13 of 16 runs failed.
- **Root cause:** the obligation takes 240 to 320 ms alone (20 runs), and keel's default timeout is 2 s. Eight provers on two cores use up the margin, so keel gives up and records `unknown`. The z3 binary then replays the file later, alone, and proves it. The test checks that the printed query means what keel asked, but it was also measuring the machine's load.
- **Fix:** `smt-replay.sh --proven`, which `must_pass.ktest` uses, gives each query 20 s. Both sides get it, because the `.smt2` sets the timeout keel was asked with. The must_fail and map replays keep keel's 2 s, since some of their queries are meant to give up.
- **Regression test:** `smt-replay/must_pass.ktest` itself. Under the same load, 16 of 16 runs passed.

### BUG-0068: a field moved out through a reference and put back was dropped as it was put back
- **Found:** 2026-11-28, in KEEL-111, while looking at why BUG-0066 went unseen: building the must-pass ownership cases for the drop checker · **Severity:** S1 (generated code dropped a value twice; with a heap-owning type, a double free; since KEEL-091)
- **Symptom:** keel-ownership(7) MOVES allows `let t = p.a` with `p: &mut Pair` when the next statement puts a value back (`p.a = v`). The elaborated program dropped the old `p.a` before that write. That was the value `t` held, so it was dropped again when `t` went. A release build ran it: four drops for three values. An assertion build stopped with "drops `(*_1).0`, which was dropped". `*r` and `a[k]` were right. `ps[k].a` was wrong in the same way.
- **Root cause:** drop elaboration (06-ownership.md section 12) tracks a local's own fields by path. A place it cannot track, `*r` or `a[k]`, is marked *vacated* when it is read as a value, and the write that refills it then drops nothing. The Field case never marked it. A field whose base is a reference (`p.a`, where `p` is dereferenced implicitly) or an index has no path, so its write assumed the old value was there.
- **Fix:** a field read as a value with no path is vacated like `*r` (`drops.cpp`, the Field case of `expr`). The moves pass already requires such a move to be refilled by the same statement or the next one (MOVE-002).
- **Regression test:** `regress/own/bug-0068-field-refill.ktest` builds and runs both forms, with each of eight values dropped exactly once and in order. `driver/erase: the must-pass ownership cases elaborate with each value dropped exactly once` runs the four must-pass ownership files through drop elaboration and the checker, unproven. Plus mutation C3 of KEEL-111.
- **Why nothing caught it:** the same gap as BUG-0066. `moves-refill-ok.kl` held the case, but as a `keel check` test the checker never saw it. The run tests of the refill rule moved out of `*r` and `a[k]`, never a field.

### BUG-0066: the drop checker counted a struct's Copy field as moved once another field was borrowed
- **Found:** 2026-11-28, in KEEL-111, building keelc/ with a dev (assertion) build · **Severity:** S2 (an internal compiler error on a valid program in assertion builds; release builds never run the checker; since KEEL-073)
- **Symptom:** `keel build` stopped with "drops: fn main, bb0: drops `_2`, which may have moved or been dropped". The smallest case is a struct `L { pos: usize, items: Vec<u8> }` with `lx.items.len()` called on it and nothing moved. The first reduction blamed an `ensures` on `L.new`, but the case without one fails too.
- **Root cause:** the drop checker (06-ownership.md section 12) follows each value as a tree of parts. A place inside a value (`&lx.items`) splits the value's part into one part per field. The split gave a field that needs no drop (`pos`) the answer "not there", meaning that it has nothing to drop. When the whole value was dropped, the checker asked whether all of its parts were there, and `pos` said no.
- **Fix:** a split tracks only the fields that need dropping. A Copy field holds nothing that could be there or not, and no path reaches it: `need()` and `gone()` stop before it.
- **Regression test:** `regress/own/bug-0066-copy-field.ktest` builds and runs the reduced program in every preset, plus mutation C1 of KEEL-111.
- **Why nothing caught it:** the regress suite's drop cases run `keel check`, which never runs the checker. Only programs built in a dev preset reached it, and none of them borrowed a field of a struct that had a Copy field. Now the must-pass ownership cases go through it too (see BUG-0068), and doing that found BUG-0068.

### BUG-0065: two forms of main, and std.io's file functions, were documented but not built
- **Found:** 2026-11-27, in KEEL-110, by the self-hosting gap audit · **Severity:** S3 (a documented feature missing: `fn main() -> i32` and `fn main(args: &[str]) -> i32` gave "has no `fn main()` to build" (C0002), and `io.read_file` gave T0004; since KEEL-024 and KEEL-054)
- **Symptom:** keel-functions(7) ENTRY POINT listed three forms of `main`, and std.io(3) listed `read_line`, `read_file` and `write_file`. Only `fn main()` and std.io's print functions existed.
- **Root cause:**
  - the pages were written ahead of the features (manual first), and nothing tested their tagged examples;
  - cgen took only `fn main()` returning `()`, and the runtime's C `main` returned 0 whatever happened.
- **Fix:**
  - the two `main` forms are built (cgen's `entry_point`, and the runtime's `keel_args`, which checks each argument is UTF-8, and `keel_exit`);
  - files are std.fs(3);
  - std.io(3) marks `read_line` as KEEL-127's.
- **Regression test:** `run/main-forms.ktest`, `run/fs.kl`, `cbmc/rt-utf8.ktest`.

### BUG-0064: a trigger with an `if` in it made Z3 refuse a query, and a refused part crashed keel
- **Found:** 2026-11-27, in KEEL-110, proving std.str's `push_u64` · **Severity:** S2 (a segfault in `keel prove`; before it, V0011 on a provable obligation, and a Z3 warning on standard output; since KEEL-031)
- **Symptom:** `keel prove` on a program that called `push_u64` died with SIGSEGV inside Z3 (`Z3_mk_and`). Once the crash was fixed, the same queries came back "z3 rejected the query: invalid pattern".
- **Root cause:** two faults.
  - **The trigger.** A quantifier is given its trigger where it is written, from terms that can be patterns (vc's `matchable`). A lemma's `ensures` such as `forall i in 0..decimal(n).len: … decimal(n)[i] …` is then substituted at each call. Substituting `n := m / 10` put the `if` of Keel's truncating division inside the trigger, and Z3 refuses a pattern with an `if` in it.
  - **The crash.** Z3 returns a null term for a part it refuses. The Z3 backend went on building on it, so the next `Z3_mk_and` dereferenced the null. The error handler had recorded the reason, but it was only read after the whole query was built.
- **Fix:**
  - `Logic::make`, which every term goes through, drops a quantifier's triggers when any of them cannot be a pattern, and the solver then chooses. The SMT-LIB that `--smt-out` prints and what Z3 is given stay the same.
  - The Z3 backend builds nothing on a null part, so the query is V0011 with Z3's reason.
- **Regression test:**
  - unit tests "a quantifier keeps only a trigger that can be a pattern (BUG-0064)" (logic) and "a part Z3 rejects makes the query Unknown with Z3's reason, not a crash (BUG-0064)" (smt);
  - `proofs/must_pass/decimal.kl`.

### BUG-0061: cvc5 corrupted the heap when keel ran it on several threads at once
- **Found:** 2026-11-26, in KEEL-093, running `tools/ci/cross_check.py` (the nightly lane) · **Reproduced and fixed:** 2026-11-27, in KEEL-110 · **Severity:** S2 (a crash of `keel prove --cross cvc5` or `--stability` with cvc5; no wrong verdict was seen; since KEEL-043)
- **Symptom:** a rare abort: glibc's `free(): invalid pointer` in the nightly lane, then `malloc(): unaligned fastbin chunk detected` in the unit test `smt/cvc5 from many threads at once`. That test ran in KEEL-110's mutation run with eight jobs, and again in about 1 in 25 runs with three provers loading the machine. It never failed on an idle machine, which is why it was not reproduced in KEEL-093.
- **Root cause:** cvc5 1.3.1 is not safe with solver instances built and run on several threads at once, even when each has its own term manager, as keel's do. The backtrace is heap corruption found in CaDiCaL's constructor during `cvc5_assert_formula`. The library itself is not instrumented, so ASan in keel's code saw nothing. Upstream has an open report of the same: cvc5/cvc5#10256, "CVC5 crashes when using multiple solver instances in parallel". KEEL-093's first suspect, cvc5's string buffers, was not it: they are thread-local.
- **Fix:** `Cvc5Solver::check` takes one process-wide mutex, so cvc5 runs one check at a time. Z3 is unaffected. cvc5 only cross-checks and replays, so the lost parallelism is small. Remove the lock when an upstream release fixes #10256 and the stress test passes under load without it.
- **Regression test:** `smt/cvc5 from many threads at once: every model's values right`. 160 runs under load pass with the lock, where it failed by about the 25th run without it.


### BUG-0059: --paranoid emitted a slice check that GCC rejects under -Werror
- **Found:** 2026-11-26, in KEEL-093, by run/str.kl's matrix (`-Wall -Wextra -Werror -pedantic`) · **Severity:** S3 (a correct program failed to build with --paranoid and those flags: C0001, exit 4; since KEEL-059)
- **Symptom:** a slice from 0, `s[0..i]`, built with `--paranoid` under GCC's `-Wtype-limits` (in `-Wextra`) and `-Werror`, failed: "comparison of unsigned expression in '< 0' is always false".
- **Root cause:** the slice check was `lo > hi || hi > len`. With `lo` the literal 0, GCC folds `0 > hi` into `hi < 0` and warns that an unsigned value never is. No run test had sliced from 0 under --paranoid.
- **Fix:** the check leaves out `lo > hi` when `lo` is the literal 0 (`0 > hi` cannot hold).
- **Regression test:** `run/str.kl` (slices from 0, on every compiler and level, with --paranoid, under -Werror).

### BUG-0058: the HIR validator rejected a payload of a type it could not see
- **Found:** 2026-11-26, in KEEL-093, by `hir_validates_every_accepted_input` on std.str(3)'s example · **Severity:** S4 (a test-tool false alarm: keel itself loads std, so the type is known; since KEEL-055)
- **Symptom:** checkdump checks one file without loading std. In `Ok(v) => Some(v)`, where `v` comes from a std function, `v`'s type is opaque, and the validator reported "a part typed {not yet typed} where the type wants T".
- **Root cause:** the validator accepted an opaque value almost everywhere (indexing, operators), but not as an enum payload.
- **Fix:** an opaque payload is accepted, as other opaque values are.
- **Regression test:** `hir_validates_every_accepted_input` over the manual's examples, std.str(3)'s among them.

### BUG-0057: a wrapping operator in a contract did not wrap
- **Found:** 2026-11-25, in KEEL-105, by hand, proving the cheat-sheet example of keel-agents(7): `assert(w +% 10 == 4)` for a `u8` `w` of 250 was V0008, though `let r = w +% 10` and `assert(r == 4)` proved · **Severity:** S1 (unsound: `assert(w +% 10 == 260)` proved for that `u8`, a false fact the rest of the proof could build on; only in contracts and ghost code, where asserts are erased, so no compiled program computed a wrong value; since W1)
- **Symptom:** in `requires`, `ensures`, `assert`, invariants, `spec fn`s, laws and ghost code, `+% -% *%` gave the unbounded result, or one wrapped at 32 bits, whatever the operands' type.
- **Root cause:** the type checker gives arithmetic in specs the type `int` (keel-arith(7) TWO WORLDS) and did so for wrapping operators too. The prover wraps at the result type's width, and an `int`'s integer kind is the default (`i32`), so `u8 +% u8` wrapped modulo 2^32.
- **Fix:** in spec and ghost code, a wrapping operator keeps its operands' machine type, as in code. Both sides must be one machine integer type (a literal takes the other's); on `int`, or on two types, it is T0001 with a help line. keel-arith(7) now says so. The prover asserts that what it wraps is a machine integer, so a regression is an internal error, not a wrong proof.
- **Regression test:** `proofs/must_pass/wrap-in-spec.kl` (u8, i8, u16 and u32 in ensures, asserts and ghost code, and calls whose ensures wrap), `regress/types/T0001-wrap-in-spec.kl` (int, and two types), with mutations W1 and W2 of KEEL-105.
- **Law that would have caught it:** none ran asserts. A law that every proven `assert` holds when the program runs, by compiling asserts as checks in a test build, would have caught this and any like it.
- **Mitigation for the class:** the other operators with a width were checked the same way. Shifts already keep their type in contracts (`(a << 1) == 400` for a `u8` is T0001), and bit operations are opaque outside `@bitvector` and right at 64 bits inside it (`(a | 1) == 0x100000001` proves, `(a & a) == 0` does not). A build that runs asserts as checks is proposed for KEEL-043 (proof stability), which runs programs anyway.

### BUG-0056: the Pages workflow could not build the site after KEEL-101
- **Found:** 2026-11-25, after KEEL-104, by reading `.github/workflows/pages.yml` while preparing the site for publishing · **Severity:** S3 (the published docs could not update; nothing in keel was wrong; since KEEL-101)
- **Symptom:** `pages.yml` ran `tools/ci/lane.sh site` with only Python installed. Since KEEL-101 the site lane runs `keel doc --std` for std's API pages, so it needs a release keel, and the job would fail before uploading anything.
- **Root cause:** KEEL-101 gave the CI site job (ci.yml) a release build, but the site is built twice, and the deploying copy in pages.yml was not changed with it.
- **Fix:** pages.yml's build job now restores ccache, runs `lane.sh deps release` and `lane.sh build release`, then the site lane, as ci.yml's site job does (10 minutes, within CI-003).
- **Regression test:** `ci_workflow_guardrails` still holds. No test runs the workflow itself: GitHub runs it, on the next push to main.
- **Law that would have caught it:** none; the two workflows have no check that their site jobs agree.
- **Mitigation for the class:** the site lane's header in tools/ci/lane.sh now says what it needs and names both workflows that run it, so a change to its needs reaches both.

### BUG-0055: `keel fmt --diag=json` printed a header and a summary for each file
- **Found:** 2026-11-25, in KEEL-104, by reading the driver while making keel fmt's SARIF one log · **Severity:** S3 (machine-readable output broke its contract; nothing about any program was wrong; released since KEEL-100 gave keel fmt diagnostics)
- **Symptom:** `keel fmt --diag=json dir` with two files gave two `{"schema":1,...}` headers and two summaries, each counting one file. keel-diagnostics(5) says exactly one header first and one summary last, so a consumer reading the last line saw only the last file's count.
- **Root cause:** keel fmt formats each file with its own SourceMap and rendered each file's diagnostics as it went, and a renderer writes a whole stream per call.
- **Fix:** `JsonLog` takes batches and writes one stream. keel fmt keeps one while it formats, as it keeps a `SarifLog` for `--diag=sarif`. `JsonRenderer` is one batch of it.
- **Regression test:** `regress/fmt/json.ktest` (three files, two broken: one header, one summary of two, valid against the schema), and law DIAG-008 (batches add up), with mutations J1 and J2 of KEEL-104.
- **Law that would have caught it:** the schema checker's line-structure check (`check_schema.py`) only ever saw the fixture's single batch. Any command that renders more than once would have failed it.
- **Mitigation for the class:** a command that renders per unit gathers into a log; the driver tests for each machine format run a command over several files. Not fixed here: `keel fmt --check --diag=json` still prints file names among the JSON lines; `--diag=sarif` refuses `--check` for that reason.

### BUG-0054: a generic struct's invariant never proved
- **Found:** 2026-11-25, in KEEL-125, by hand, proving `struct Buf<const N: usize> { ... } invariant len <= N` and then the same with a type parameter · **Severity:** S2 (correct programs refused; nothing unsound: the check could not pass, and the fact assumed from it said nothing about the instance's fields; released since KEEL-040 gave struct invariants and KEEL-027 generic structs)
- **Symptom:** `struct W<T> { v: T, len: usize } invariant len <= 5` and `W { v: 1u8, len: 0 }` was V0012, "the invariant of `W<u8>` may not hold when it is built". Every invariant of a generic struct that read a field failed wherever a value was built, passed or returned.
- **Root cause:** the invariant was lowered once, its `self` of the generic type `W<T>`. The prover names a field's accessor after the struct's type, so the invariant asked about `W<T>.len` of the value, while the value's fields were `W<u8>.len`: two unrelated functions. A const parameter in the invariant had no value at all.
- **Fix:** a generic struct's invariant is lowered again for each instance the program has, with the instance's arguments in place (as a generic function's body is), and the prover uses the instance's.
- **Regression test:** `proofs/must_pass/const-generics.kl` (`Tagged<T>`, kept at two types) and `proofs/must_fail/const-generics.kl` (`Tagged<T>` broken; `B<N>` kept at 8, broken at 3), with mutation L3 of KEEL-125.
- **Law that would have caught it:** VC-001's corpus had no generic struct with an invariant. Any one would have.
- **Mitigation for the class:** what is lowered once for a generic (an invariant, a `where`) is checked to be in an instance's terms wherever the prover reads it; the HIR validator now checks each instance invariant's `self` is that instance.

### BUG-0053: `keel run` refused a build option by suggesting that same option
- **Found:** 2026-11-24, in KEEL-084, by hand, trying `keel run --target` · **Severity:** S3 (a misleading message; nothing built or proven wrongly; released since KEEL-059)
- **Symptom:** `keel run m.kl --target=x` said ``unknown option `--target=x` for `keel run`; did you mean `--target`?``, and the same for `--emit` and `-o`, under `keel run` and `keel test`. The suggestion was the option it had just refused.
- **Root cause:** build's own options are parsed only for `keel build`, but `known_for()` lists them for every building command, so the did-you-mean search found the refused option itself, at distance 0.
- **Fix:** a build-only option given to `keel run` or `keel test` is refused by name: ``-o` is for `keel build`, not `keel test``.
- **Regression test:** `driver/keel build and keel run: their options, and the targets` (with mutation D7 of KEEL-084).
- **Law that would have caught it:** none. A did-you-mean that offers back the word it refused is never useful; the driver's tests now refuse `--target` under `keel run` and `-o` under `keel test`.
- **Mitigation for the class:** a refusal is tested for every option the command does not take, not only for unknown words.

### BUG-0024: `forall (self): true` crashed `keel check` (and PARSE-009, once in a long while)
- **Found:** 2026-11-18, as a PARSE-009 segfault in one full `-j8` run during KEEL-022. It was not reproduced in 12 runs of 10k cases or under ASan, and stayed open for two tickets. It recurred in the clang preset's final run for KEEL-050. Looping that binary caught it on run 38 with the seed kept, and the seed crashed every time. · **Severity:** S1 (a crash in the compiler on a one-line program)
- **Symptom:** a segfault in the AST walker. Minimal input: `spec fn s() -> bool = forall (self): true`. `keel check` crashed in the resolver and type checker too, since every stage read the binder's type.
- **Root cause:** `params()` serves function and quantifier binders alike, and accepts `self` (a method's receiver), which has no type. A quantifier's binders are `name: type` (keel-spec(7)), so every later stage dereferences their type unguarded. The law found it by a chain: an edit turned a binder list into `forall ( } : int, ...`, and recovery skipped forward into a later `[1, self]`, whose `self` became a "parameter". The failure was deterministic given the seed. It was rare (about 1 in 40 runs of 10k cases), not load-dependent: both sightings came in full-suite runs only because that is where PARSE-009 runs most.
- **Fix:** a quantifier's `params(/*allow_self=*/false)`: there `self` is P0002 ("expected a parameter name or `)`, found `self`"), one message, and the binder list holds only typed binders.
- **Regression test:**
  - `regress/parse/quantifier-self.kl` runs every stage
  - `tests/fuzz/parse/regressions/quantifier-self-binder` is replayed in every build
  - with the fix reverted, both fail, the replay with a segfault
  - the crashing seed passes on the clang build
- **Law that would have caught it:** PARSE-003 (totality), had the fuzzers produced `forall (self)`. PARSE-009 did, at a low rate.
- **Mitigation for the class:**
  - **Rare crashes must be chased, not filed.** The seed was lost twice because ctest's log did not keep the output. Rerunning the same binary in a loop, saving the output of any crash, found it within 40 runs. That loop is now the procedure for an unreproduced law crash (`tools/ci/lane.sh` has no target for it yet; noted in OPEN_QUESTIONS Q-13).
  - **Shared parsing helpers need per-caller rules.** `params()` had one caller, then three. Each new caller of a helper must state what it may return.
  - **Fuzz the whole front end.** The parse fuzz target walks only trees that parsed cleanly, and stops at the parser. A `check` target running every stage (as `keel check` does) would have reached the resolver and checker crashes directly. Noted as Q-13's second part.

### BUG-0035: a `&mut` inside an argument did not make the caller forget
- **Found:** 2026-11-20, in KEEL-042, writing its soundness tests · **Severity:** S1 (a false proof)
- **Symptom:** `let b = set(Some(&mut v))` left the prover sure `v` was unchanged, so `ensures result == 1` with `v` returned proved. A `set` that passes the payload on to a `&mut` function (`Some(r) => bump(r)`) changes `v`.
- **Root cause:** the call rule (KEEL-040) made only a direct `&mut` argument's root unknown after a call. A second-class argument with a `&mut` inside it, such as an `Option<&mut u32>` or a variable holding one, was treated as a plain value.
- **Fix:** after a call, every argument whose parameter type has a `&mut` in it, other than a direct `&mut` parameter (which the callee's `ensures` describe), makes every local it may point into unknown (`after_call`, with `points_`).
- **Regression test:** `proofs/must_fail/references-soundness.kl` `mut_inside_an_argument`; `proofs/must_pass/references.kl` `keeps_what_no_mut_reaches` (no more than that is forgotten).
- **Law that would have caught it:** a law that every local a call may reach is unknown after it unless an `ensures` says otherwise. KEEL-075's validator should check the reach sets on KIR.
- **Mitigation for the class:** "what a call may change" is computed in one place (`roots`) from types, not from argument shapes.

### BUG-0052: a trusted block's tail expression was not walked by the prover
- **Found:** 2026-11-22, in KEEL-080, by mutation V3 surviving its trap · **Severity:** S3 (proofs that should pass failed, and calls in the tail were not seen; nothing accepted wrongly; never released)
- **Symptom:** `trusted { claim(x) }`, with the call as the block's last expression, left no trace in the proof. A trap meant to catch a mutant that keeps facts from inside a block still failed with the mutant in place, because no fact from the tail ever arrived.
- **Root cause:** `trusted_block()` walked the block's statements only. A block's tail is `kids[0]`, which `block()` evaluates and `trusted_block()` copied the loop from without it.
- **Fix:** the tail is walked too, inside the trusted context, before the block's writes are made unknown.
- **Regression test:** `proofs/must_fail/trusted-soundness.kl` `leak` (with mutation V3 of KEEL-080).
- **Law that would have caught it:** none; mutation testing did.
- **Mitigation for the class:** a block walker that does not reuse `block()` must handle the tail, and its mutants need a trap whose effect is in the tail.

### BUG-0051: a write through a raw pointer left the prover sure the local was unchanged
- **Found:** 2026-11-22, in KEEL-080, probing the trusted-block rule before closing the ticket · **Severity:** S1 (a false proof; never released)
- **Symptom:** `var x: u8 = 1; trusted { let p = &mut x as *mut u8; *p = 7 }; x` proved `ensures result == 1`, and the program returned 7. Making the pointer in one trusted fn (`addr(&mut x)`), setting `x = 1`, then writing through it in a later block, a trusted fn or a verified wrapper of one proved the same.
- **Root cause:** the block rule made unknown only what the block assigns by name and writes through a reference. A pointer write names no local, and a pointer carries no borrow, so it may write a local long after the `&mut` it came from has ended.
- **Fix:** each function's exposed locals (every root of a `&mut` it takes, and its `&mut` parameters) get new values after every trusted block and every call of a function that may run trusted code, computed over the call graph (`writers()`, `expose()`; keel-trusted(7) "What a pointer may write"). Decided with the user: address-taken locals, not the trusted code's promise alone.
- **Regression test:** `proofs/must_fail/trusted-soundness.kl` `same_block`, `later_block`, `reassigned`, `through_wrapper`; `proofs/must_pass/trusted.kl` `unreached` (a local with no `&mut` keeps its facts, and a trusted fn's `ensures` about its `&mut` argument still hold).
- **Law that would have caught it:** a law that after trusted code every local a pointer may reach is unknown. The VC has no notion of reach for pointers, so none was written.
- **Mitigation for the class:** every new way to write memory is checked against "what the prover thinks is unchanged", with a must_fail trap for each path a write can take (same block, later block, callee, transitive callee).

### BUG-0050: a generic's `&[T]` parameter could not take an array argument
- **Found:** 2026-11-22, in KEEL-092, writing `slice.sort(&mut a)` · **Severity:** S2 (valid programs rejected; nothing accepted wrongly)
- **Symptom:** with `a: [u32; 6]`, `slice.sort(&mut a)` was T0001 twice: "a type argument of this call cannot be inferred", and "expected `&mut [{error}]`". A concrete `fn show(a: &[u32])` took `&a` fine.
- **Root cause:** `unify()` binds type parameters by matching type shapes, kind for kind. An array is not a slice, so `[u32; 6]` against `[T]` bound nothing, although the argument coerces.
- **Fix:** a slice pattern binds its element from an array's element.
- **Regression test:** `regress/types/data/array-to-slice.kl`; `run/slice.kl`.
- **Law that would have caught it:** none. The typed generator writes no generic calls with array arguments.
- **Mitigation for the class:** each coercion the checker allows at a call (array to slice, `&mut` to `&`) is checked against inference as well as against the parameter.

### BUG-0049: keel solved its quantifiers at weight 0, while the SMT-LIB it printed meant weight 1
- **Found:** 2026-11-22, in KEEL-092, chasing why heap sort timed out in keel but not in `z3` on the same `--smt-out` query · **Severity:** S3 (proofs failed that should pass; nothing accepted wrongly)
- **Symptom:** obligations that the `z3` binary proved in 0.03 s from `keel prove --smt-out` timed out in `keel prove`, even at 30 s.
- **Root cause:** `Z3_mk_quantifier_const` was called with weight 0. The printed SMT-LIB gives no weight, which is Z3's default of 1. Weight 0 makes every instance free, so chains of instances are never held back. keel's in-process queries were not the queries it printed, which the smt-replay tests check.
- **Fix:** weight 1 in the API, as printed.
- **Regression test:** `proofs/must_pass/slice.kl` (sift_down's proofs time out at weight 0); mutation S1 of KEEL-092.
- **Law that would have caught it:** a law that keel's verdict and the `z3` binary's on the printed query agree. smt-replay checks this, but only for queries both find easy, so weight 0 never showed there.
- **Mitigation for the class:** the query keel prints is built from the same settings as the one it solves. Every solver parameter is named in one place, and the printer writes each of them.

### BUG-0048: calls inside quantifiers were less known than outside
- **Found:** 2026-11-22, in KEEL-092, proving that a swap keeps every count · **Severity:** S3 (proofs failed that should pass; nothing accepted wrongly)
- **Symptom:** three cases failed, each correct:
  - `ensures forall (x: u32): count(a, x, n) == count(a, x, n - 1) + ...`, with `count` recursive;
  - `forall i in 0..a.len: a[i].cmp(&a[i]) != Greater`, V0011 "the prover cannot reason about this yet";
  - `reveal slice.le`, which changed nothing for a generic spec function's instance.
- **Root cause:** three gaps.
  - A spec call inside a quantifier was replaced by its body with no defining fact, so `count(a, x, n)`'s body and the separate call `count(a, x, n - 1)` never met. Outside quantifiers each expansion records `app == body`. keel-spec(7) claimed that inside a quantifier "a call unfolds once".
  - A pure function of another module, called inside a quantifier, needed a fresh name for its result, which a quantifier cannot have.
  - Fuel was keyed by the instance's `DefId`; `reveal` names the generic's.
- **Fix:**
  - Inside a quantifier the definition is stated too, quantified over the enclosing binders it mentions and triggered by the call.
  - A pure call there is its value, the term its laws are about.
  - An instance knows its generic (`Function::generic`), and fuel is looked up by either.
- **Regression test:** `regress/prove/quantifiers-092.kl`; mutations Q1 to Q3 of KEEL-092.
- **Law that would have caught it:** a law that a quantifier's body proves what the same body proves for a fixed fresh value. The generator writes no quantifiers.
- **Mitigation for the class:** whatever the VC does for a term outside a quantifier, it does inside one, with the facts quantified, rather than leaving the term unknown.

### BUG-0047: after a `match`, what an arm learned and which arm ran were forgotten
- **Found:** 2026-11-22, in KEEL-092, proving binary search · **Severity:** S3 (proofs failed that should pass; nothing accepted wrongly)
- **Symptom:** with `match a[mid].cmp(x) { Less => { below(...); lo = mid + 1 } Greater => { above(...); hi = mid } Equal => return Some(mid) }`, the loop invariant after the match was V0006. Its counterexample had every element equal to `x`: the `Equal` case, which had returned.
- **Root cause:** `join_arms` kept only each local's new version, picked by the arms' conditions. It dropped what each arm had learned (a lemma's ensures), and it did not say that one of the arms that went on had run. An `if` has kept both since KEEL-096.
- **Fix:** after the join, `ran_i ==> learned_i` for each arm that went on, and `ran_0 || ran_1 || ...`. `ran_i` is the arm's test and guard, with no earlier arm's.
- **Regression test:** `regress/prove/match-arms.kl`; mutations M1 and M2 of KEEL-092.
- **Law that would have caught it:** a law that a `match` proves what the `if` chain it stands for proves (keel-control(7)). The two are not compared.
- **Mitigation for the class:** `match` and `if` join through one routine.

### BUG-0046: struct equality said nothing about functions of the values
- **Found:** 2026-11-22, in KEEL-092, proving insertion sort of a struct ordered by one field · **Severity:** S3 (proofs failed that should pass; nothing accepted wrongly)
- **Symptom:** from `forall k in 0..n: b[k] == a[k]` and `le(a[p], a[q])`, with `le` opaque, `le(b[p], b[q])` did not follow at a struct type. A counterexample gave the two slices different handles with equal fields.
- **Root cause:** `==` on structs is field by field. A struct value is a handle, and nothing said that two handles with equal fields are one value, so a function of the handle could differ. A fact for every handle (`h == mk(fields of h)`) was tried and dropped: it left Z3 no model where a counterexample was wanted, and must_fail tests went from counterexamples to timeouts.
- **Fix:** each struct equality the VC builds also states, for that pair, `fields equal ==> a == b`, quantified over the enclosing binders it mentions. Only compared pairs are constrained.
- **Regression test:** `regress/prove/quantifiers-092.kl` (`framed`); `proofs/must_pass/slice-structs.kl` at `Job` and `Ticket`; mutation B1 of KEEL-092.
- **Law that would have caught it:** a congruence law: equal values give equal results of every function. The generator has no structs in contracts.
- **Mitigation for the class:** any value the logic splits into parts (structs, shapes) states how the parts determine the whole wherever it is compared.

### BUG-0045: a `pub` law about a pure function was inert where it was imported
- **Found:** 2026-11-22, in KEEL-092, stating what std.core's `cmp` of `u32` means · **Severity:** S3 (proofs failed that should pass; nothing accepted wrongly)
- **Symptom:** with `pub law third_at_most(x: u32): third(x) <= x` in `lib`, where `third` is a pure `=` function, `law from_third_law(x: u32): third(x) <= x + 1` in a module using `lib` was V0013.
- **Root cause:** stating an imported law as a fact, a call of a pure function of the law's module went through the ordinary call path. It got a fresh constant equal to its value at the law's bound variables, outside the quantifier, so the fact was about nothing a call site has. Trait laws had been stated "as values" since KEEL-028. Imported laws had not, and no test used one about a pure function.
- **Fix:** an imported law is stated as values too (`as_values_`).
- **Regression test:** `regress/modules/proofs.ktest` (`from_third_law`); mutation L1 of KEEL-092.
- **Law that would have caught it:** a law that an imported law's fact, instantiated at a call's arguments, matches the call's term. Laws are not generated.
- **Mitigation for the class:** a law is stated as a fact in one routine, whatever kind of law it is.

### BUG-0044: an integer literal past u64.MAX in a contract wrapped silently (a false refutation, and a false proof waiting)
- **Found:** 2026-11-22, in KEEL-091, stating `two_to(64) == 18446744073709551616` · **Severity:** S1 (a contract meant something other than what it said)
- **Symptom:** `law p(): id(18446744073709551616) == 2 * id(9223372036854775808)` was V0013, "law may not hold". Where a literal is a mathematical `int` (a spec function's argument, a contract next to a `T: Int`), one of 2^64 or more took a different value. A contract comparing against it could prove what is false.
- **Root cause:** the lexer keeps a literal's digits at any length, and `parse_int` reports `overflow` past 64 bits. The type checker refused an overflowing literal only when its type was a machine integer. For `int` it accepted the literal, and lowering stored the wrapped 64-bit value in the HIR.
- **Fix:** an overflowing literal of type `int` is T0001, "larger than a literal can be: 18446744073709551615 (u64.MAX)", with help to write it as an expression. Nothing is wrapped.
- **Regression test:** `regress/types/data/int.kl` (`law huge`) and `int-messages.ktest` (the message); mutation Y6 of KEEL-091.
- **Law that would have caught it:** a law that a literal's HIR value is its digits, for every literal the checker accepts. The typed generator writes literals in machine ranges only.
- **Mitigation for the class:** every place a literal's value leaves `parse_int` must look at `overflow`. A literal with no 64-bit value cannot be accepted at all.

### BUG-0043: a block whose value is a call of a spec function lost its value
- **Found:** 2026-11-22, in KEEL-091, writing std.num's contracts · **Severity:** S2 (valid programs stopped with an internal error; nothing accepted wrongly)
- **Symptom:** `spec fn g(x: int) -> int = if x == 0 { 1 } else { t(x) }`, with `t` a spec function, stopped the compiler: "the HIR validator rejected the lowered program … a block without a value typed int". The same held in any contract or ghost code with a spec call as a block's last expression.
- **Root cause:** lowering read any non-exec call in tail position as a lemma call, whose value is `()`, and made it a statement. A spec function's call is non-exec too.
- **Fix:** only a call whose type is `()` becomes a statement; any other call stays the block's value.
- **Regression test:** `regress/prove/spec-call-tail.kl` (a spec body, a braced body, both branches, and a contract); mutation W1 of KEEL-091.
- **Law that would have caught it:** the HIR validator did. Its law (well-typed source lowers to valid HIR) is checked only on the generator's W1 programs, which have no spec functions.
- **Mitigation for the class:** "what kind of call is this" is decided from the callee's kind and type, never from the mode alone.

### BUG-0042: `Some(a + b)` in a contract of a generic stopped the compiler
- **Found:** 2026-11-22, in KEEL-091, writing `checked_add`'s contract · **Severity:** S2 (valid programs stopped with an internal error; nothing accepted wrongly)
- **Symptom:** `ensures result == (if ... { Some(a + b) } else { None })` failed validation: "a part typed int where the type wants T". It failed with a concrete `u8` too.
- **Root cause:** in a contract `a + b` is a mathematical `int`, which may stand where an integer type is expected. The validator's exemption compared the payload with the enum's generic parameter `T`, not with the instance's argument, so `int` against `T` failed.
- **Fix:** `payload_fits` substitutes the instance's arguments into the generic payload type before the exemption.
- **Regression test:** `proofs/must_pass/num.kl` (every checked operation's contract, at ten types); mutation H1 of KEEL-091.
- **Law that would have caught it:** the same validator law as BUG-0043, on programs with generic enums in contracts.
- **Mitigation for the class:** each rule about a generic type's parts substitutes the instance first.

### BUG-0041: a function of a generic type, called through the type, was never instantiated
- **Found:** 2026-11-21, in KEEL-074, writing `Vec.new()` · **Severity:** S2 (valid programs rejected; nothing accepted wrongly)
- **Symptom:** with `impl<T> W<T> { fn mk(x: T) -> W<T> }`, `let w: W<u8> = W.mk(1)` was T0001, "expected `W<u8>`, found `W<T>`", and the literal T0001 too. Every static function of a generic type was unusable; std's Option and Result have none, so nothing met it.
- **Root cause:** a call's type arguments are found by `instance()`, from the expected type and the arguments (KEEL-027). Calls through a name reach it through the resolver's use. Calls through a type, `W.mk`, resolve as a field (`Typing::targets`), and that path called `associated()` and stopped, with the generic signature.
- **Fix:** a call whose callee is such a target goes through `instance()` too, as a generic function does.
- **Regression test:** `run/associated-generic.kl` (from the expected type, from an argument, and a function with no arguments at all); `must_pass/vec.kl` (`Vec.new()`).
- **Law that would have caught it:** none generated generic types with static functions. The typed generator writes W1 programs.
- **Mitigation for the class:** every way a call can name its callee goes through `instance()`.

### BUG-0040: two methods of the same name on different types had the same C name
- **Found:** 2026-11-21, in KEEL-028, writing `run/traits.kl`, where `Version` and `Letter` both implement `eq` · **Severity:** S2 (a valid program not compiled; nothing accepted wrongly)
- **Symptom:** `keel run` on a program with `impl Eq for Version` and `impl Eq for Letter` failed in the C compiler with a redefinition of `keel_main_eq`. Inherent methods had the same problem (`impl A { fn f(&self) }` and `impl B { fn f(&self) }`).
- **Root cause:** `mangled()` built a function's C name from its module, its name and its instance's type arguments. A method's type was not part of it. Every earlier program had distinct method names in a module.
- **Fix:** `hir::Function::owner` is the impl's type, and `mangled()` puts it before the name (`keel_main_Version__eq`).
- **Regression test:** `run/traits.kl` (two `eq`s, run on every compiler and level of the matrix); mutation C1 of KEEL-028.
- **Law that would have caught it:** a law that distinct HIR functions have distinct C names. The backend has none; `typed_gen` writes no methods.
- **Mitigation for the class:** the C name is derived from everything that identifies a function (module, owner, name, instance), so two functions in a module can share a C name only if they share all of those.

### BUG-0039: a definition in one branch lent its type's range to every path (false proofs)
- **Found:** 2026-11-21, in KEEL-027, by the proofs lane's mutation testing: a mutant that made `digit`'s contract stronger (`c < 47` for `c < 48`), and so false, still proved · **Severity:** S1 (false proofs, in ordinary code, since W1)
- **Symptom:** a branch that defines a value with machine arithmetic, `if c >= 48 && c <= 57 { let x = c - 48; ... }`, made `c >= 48` known on every path. So `ensures result == 0 ==> c > 57` proved, though the `else` branch returns 0 for `c = 10`. The same went for a struct field (`P { x: c - 47 }`) and a variant payload (`Some(c - 48)`, `Ok(c - 48)`).
- **Root cause:** the prover keeps two kinds of fact: those on the current path, and `facts_`, which hold on every path. `facts_` is for definitions, which constrain only the new variable they define: `x == c - 48`. But `fresh()` also put each new variable's type range there, `0 <= x <= 255`. Together the two say `c - 48 >= 0` on every path. A definition is only safe on every path if it constrains nothing but itself, and the range made it constrain `c`. The range of `x` is true only where `x` is computed, where its overflow obligation proved it.
- **Fix:** a variable defined as a value, and the handle of a struct or variant built from values, get no range fact (`define()` and `fresh(..., ranged = false)`). Their ranges follow from their values on their own path. A variable with no value (a parameter, a call's result, a havoc) keeps its range, which constrains only itself. No program in the proof corpus needed the leaked facts.
- **Regression test:** `proofs/must_fail/facts-on-paths.kl`, four traps: `let`, struct field, `Some` and `Ok` payloads.
- **Law that would have caught it:** none ran this shape. The must_fail corpus had wrong claims about a branch's own values, never about the other branch, and the mutation lane mutates bodies and contracts but had not met a contract whose strengthening is false only on the other branch. A law checking that what the prover takes as true on every path holds on every path would. There is none yet; the rule is recorded as VC-004.
- **Mitigation for the class:** any new fact for `facts_` must constrain only the variable it defines. `fresh` and `define` now say so, and the ledger row VC-004 holds it.

### BUG-0038: a `match` arm `{ return e }` in a value was an internal compiler error
- **Found:** 2026-11-21, in KEEL-027, writing out what `?` means · **Severity:** S2 (valid code rejected with an internal error, nothing accepted wrongly)
- **Symptom:** `let x = match r { Ok(v) => v, Err(e) => { return Err(e) } }` stopped `keel` with "the HIR validator rejected the lowered program: a block without a value typed u32". The same code in statement position, or with the `return` outside a block, was fine.
- **Root cause:** the type checker typed a block against what was expected (`expect(expected, t)`), and returned the expected type even when the block's own type was `never` (it ends in `return`, `break` or `continue`). So the arm's block was `u32` and had no value, which the validator rightly refuses. Every earlier test returned early from a statement (`if c { return ... }`), never from an arm that is a value.
- **Fix:** a block that ends in a diverging statement is `never`, whatever is expected, as long as `never` fits (it always does).
- **Regression test:** `proofs/must_pass/generics.kl` `written_out`. `?` is lowered to the same shape, but built directly in HIR with a `never` block, so it does not go through the checker's block typing. Mutation G28 of KEEL-027, the fix switched off, survived until `written_out` was added.
- **Law that would have caught it:** none generated `return` inside a `match` arm's block. The typed generator (`typed_gen`) writes no early returns.
- **Mitigation for the class:** the HIR validator caught it as an internal error rather than miscompiling, and checks every lowered program in every test.

### BUG-0037: passing a `&mut` did not conflict with a shared reborrow through it
- **Found:** 2026-11-21, in KEEL-075, by ALIAS-001 (the aliasing validator on generated programs) · **Severity:** S1 (an aliasing program accepted, so a false proof)
- **Symptom:** `let s = &*r; bump(r); *s` passed `keel check`, though `bump` writes what `s` reads. So did `let s = &*r; let r2 = r; *r2 = 1; *s`. The prover takes a reference's value at the borrow, so with `ensures result == 0` and `bump` setting 1, the claim proved.
- **Root cause:** the borrow checker counted an operand of reference type as a read, so that a `&mut` argument lends again rather than moves (KEEL-072). For a `&mut` argument or a `&mut` copy, though, that is a new `&mut` use of what it points to. A read is allowed under the shared loan of `*r` that `&*r` makes. Every test passed a `&mut` reference under a `&mut` reborrow (which forbids reads too) or under none.
- **Fix:** passing or copying `r: &mut T` is a `&mut` borrow of `*r` against the live loans: O0002, "cannot borrow `*r` as `&mut`: it is borrowed".
- **Regression test:** `regress/own/borrows-O0002.kl` `passed_under_a_shared_reborrow` and `copied_under_a_shared_reborrow`; `borrows-ok.kl` `passed_after_the_shared_reborrow_ends`.
- **Law that would have caught it:** ALIAS-001 did. The validator counts a non-Copy operand as a move, and a `&mut` is not Copy.
- **Mitigation for the class:** the validator runs on every accepted program in assertion builds, and ALIAS-001 on generated ones. A checker rule that forgets a use now has a second, differently written rule to disagree with.

### BUG-0036: a loop did not forget what its calls changed through `&mut`
- **Found:** 2026-11-20, in KEEL-042 · **Severity:** S1 (a false proof)
- **Symptom:** `while ... { if n < 5 { bump(&mut n) } }` then `ensures result == 0` returning `n` proved: the loop's head kept `n`'s value from before the loop.
- **Root cause:** the loop rule (KEEL-036) forgets the locals the body assigns, found syntactically from assignments. A call with `&mut n` changes `n` without assigning it, so `n` was missing from the set. It has been there since `&mut` arguments existed (KEEL-040), and no test had a `&mut` call in a loop with a claim about the value afterwards.
- **Fix:** the changed set also takes every place the body takes `&mut` of, every local a `&mut`-carrying call argument may point into, and what the references it writes through borrow (`lent`, `reaches`).
- **Regression test:** `proofs/must_fail/references-soundness.kl` `mut_call_in_a_loop` and `write_through_in_a_loop`.
- **Law that would have caught it:** none ran this shape (KEEL-075's validator checks ownership, not the VC's changed sets).
- **Mitigation for the class:** the changed set and the call rule now share `roots`. A new way of changing memory must be added to both, and architecture 07 section 20 says so.

### BUG-0034: a payload that is a reference was matched as what it points at
- **Found:** 2026-11-20, in KEEL-071, writing the move tests over `Option<&mut u32>` · **Severity:** S2 (an internal error on a valid program, and a valid program rejected)
- **Symptom:** `Some(_)` against an `Option<&mut u32>` stopped `keel check` with "the HIR validator rejected the lowered program: a sub-pattern typed u32". `Some(x)` against an `Option<&u32>` bound `x` as a `u32`, so `*x` was T0001 ("`*` needs a reference").
- **Root cause:** the checker's `pattern()` and lowering's both stripped references from the type at every level of a pattern, not just from the subject. A payload's type is what it is. The validator, which re-derives sub-pattern types from the enum's description, caught the mismatch the checker created.
- **Fix:** only `match` strips the subject's references; sub-patterns take payload and field types as they are.
- **Regression test:** `run/ref-payloads.kl` (proven, built and run), `regress/own/moves-ok.kl`.
- **Law that would have caught it:** none ran it: the corpus had no enum with a reference payload, since second-class values were first used in W4. HIR-001's generator writes W1 only.
- **Mitigation for the class:** the ownership corpus (`regress/own/`) uses reference payloads throughout, and the W4 generator work (KEEL-075's validator) should add second-class types.

### BUG-0033: a package named like a runtime name mangled its functions into the runtime's
- **Found:** 2026-11-19, in KEEL-060, by the DRV-001 property (random command lines; an earlier case had run `keel new test`) · **Severity:** S2 (a valid program fails to build: exit 4, C0001)
- **Symptom:** in a package named `test`, `keel run` and `keel test` failed in the C compiler: `fn main()` mangled to `keel_test_main`, which KEEL-060 had just added to the runtime as the test harness. The same was possible before KEEL-060: a package `std` with `fn io_print` is `keel_std_io_print`, std.io's function; `panic` with `fn str` is `keel_panic_str`.
- **Root cause:** user names (`keel_<package>_<fn>`) and the runtime's and backend's own names (`keel_<word>_...`) share one namespace, and nothing kept a package name from being one of those words. The mapping table (architecture 09 section 3) never said.
- **Fix:** the package's part of a C name gets a trailing `_` when it is the first word of a runtime or backend name (`test`, `std`, `panic`, `trap`, `write`, `program`, `expect`, `str`, `eq`, `slice`, `match`, `rt`, `unreachable`, `arr<n>`): package `test`'s main is `keel_test__main`. The double `_` cannot begin any runtime name.
- **Regression test:** `run/package-names.ktest`; DRV-001.
- **Law that would have caught it:** CG-002 over packages with every name, had the run corpus had one; DRV-001 did.
- **Mitigation for the class:** a new runtime or backend name whose first word is new must join the list in `package_part` (compiler/cgen/src/cgen.cpp); the comment there says so, and architecture 09 section 9 names the rule.

### BUG-0032: the manual's examples were never run as tests, and two of them were wrong
- **Found:** 2026-11-19, in KEEL-041, while checking which W3 manual examples it should satisfy · **Severity:** S3 (wrong documentation; no wrong compiler behaviour)
- **Symptom:** `KEEL_IMPLEMENTED_WAVE` in `CMakeLists.txt` was still 0 after W1 and W2, so no tagged manual example ran under `ctest -L manual`. Raised to 2, one W2 example failed: keel-control(7)'s `contains` declared `var i = 0` (an `i32`) and compared it with `a.len` (T0001). Among the W3 examples, keel-types(7)'s `area` computed `3 * r * r` in `u64` from a `u32` radius, which overflows (V0003, counterexample `Circle(2479700525)`). Five keel-spec(7) examples named definitions they did not show.
- **Root cause:** the wave wrap-up checklist did not include raising `KEEL_IMPLEMENTED_WAVE`. The testing strategy says "finishing a wave means raising it", but that sentence lived in a doc, not in the procedure followed at each wave's end. MANUAL-002 stayed "Stated" in the ledger, which should have been noticed.
- **Fix:** the value is 2 now, and becomes 3 at the W3 wrap-up. The two examples are fixed (`var i: usize`, `Circle(u16)`). The extractor gained hidden `test-context` blocks, so a fragment can name definitions it does not show, and the keel-spec(7) examples use them.
- **Regression test:** `manual/keel-control.7-2.kl` and the other `ctest -L manual` tests; `smoke/manual/context_blocks.ktest`, `smoke/manual/rejects_unterminated_context.ktest`.
- **Law that would have caught it:** MANUAL-002, had it been enforced.
- **Mitigation for the class:** a ledger row left "Stated" past the wave it names is a finding at that wave's exit gate. The W3 wrap-up raises the wave and checks every row's status.

### BUG-0031: assigning to an element of a `let` array was an internal compiler error
- **Found:** 2026-11-19, while writing KEEL-026's place rules · **Severity:** S2 (a crash on a plain mistake: exit 3 instead of T0006)
- **Symptom:** `let a = [1u8, 2]` then `a[0] = 3` made `keel check` stop with "internal compiler error: the HIR validator rejected the lowered program: an assignment to something that is not a var".
- **Root cause:** the type checker reported T0006 only for a place that is a bare name. For elements, fields and `*p` it left the check to "KEEL-024 and KEEL-026", so the mistake reached lowering unreported. The HIR validator, which re-derives the rule independently, then caught it as an internal error.
- **Fix:** `immutable()` in the checker judges every place: a `var`, or anything reached through `&mut`. The same rule serves `&mut self` method calls.
- **Regression test:** `regress/types/data/T0006.kl` (line 26: an element of a `let`; also fields of a `let` and of a parameter, through `&`, and `&mut self` calls).
- **Law that would have caught it:** none ran on assignments to elements of immutable arrays: HIR-001 generates only programs that check. The validator was the net, and it held: no wrong program got through.
- **Mitigation for the class:** a rule the validator enforces must have a checker rule with a user-facing code. A TODO pointing at a later ticket is not a rule.

### BUG-0030: keel.toml's reader accepted a file with no [package], and placed a report past the end of the text
- **Found:** 2026-11-19, by law TOML-001 on its first run, before KEEL-055 merged · **Severity:** S2 (a build could start from an unnamed package; a renderer reading past the text)
- **Symptom:**
  - An empty keel.toml reported "keel.toml has no [package]", yet `read_manifest` still returned a manifest, with an empty name.
  - The one-character file `0` reported "expected `=`" at bytes 1 to 2 of a 1-byte text.
- **Root cause:**
  - The checker counts what it reports to decide whether a manifest is valid. That one report went straight to the sink, bypassing the count.
  - A syntax error at the end of a line widened its span to one byte, even when the line had no byte left.
- **Fix:** every report goes through the counting `report()`, and every syntax-error span is clamped to its line.
- **Regression test:** `driver/TOML-001` (both counterexamples, by its generator), and `driver/D0001: missing or invalid package keys, and keel's version`.
- **Law that would have caught it:** TOML-001 did, which is why it states both halves: "a manifest exactly when nothing was reported", and "every place inside the text".
- **Mitigation for the class:** a reader whose result depends on "did I report anything" should ask the sink, or have one reporting path. Here the syntax step asks the sink and the key step has one `report()`.

### BUG-0029: `keel prove` passed a false law, an unproved test block, and a reachable `unreachable()`
- **Found:** 2026-11-19, writing KEEL-044's must_fail placeholders for V0013 and V0014: both said "proved 0 obligations" and exited 0 · **Severity:** S1 (`keel prove` reported success for claims it never checked, against P1, nothing is skipped)
- **Symptom:**
  - `law double_is_square(x: int): double(x) == x * x` proved
  - `test "t" { let y = 255u8 + 1 }` proved
  - `fn sign(x: i32) -> i32 { if x > 0 { return 1 } if x < 0 { return -1 } unreachable() }` proved, although `x == 0` reaches `unreachable()`
- **Root cause:**
  - Lowering does not carry laws or test blocks yet (W3), and nothing reported that, so they were silently not proved.
  - `unreachable()` and `panic` resolve as built-ins. The VC generator treated any call outside the module as "no precondition, any result", the right rule for std.io's functions, but `unreachable()` *claims* that its path is impossible, and accepting that claim unchecked is believing it.
  - V0011 covered every unsupported *expression* and statement, but nothing covered unsupported *items*.
- **Fix:**
  - Lowering records each law and test block as `hir::Deferred`, and the prover reports each one as V0011, naming its ticket (KEEL-041, KEEL-060).
  - `unreachable()` is now the V0014 obligation (goal `false` on its path, with a counterexample), and nothing after it runs.
  - `panic` ends its path.
  - Both compile (`keel_panic_str`, `keel_unreachable` in rt).
- **Regression test:**
  - `proofs/must_fail/V0014-unreachable.kl`
  - `proofs/must_pass/builtins.kl`
  - `proofs/must_fail/V0013-law.kl` and `V0012-type-invariant.kl` (XFAIL until W3, now failing as V0011, not passing)
  - `run/builtins.kl`
  - `smoke/run/panic.ktest`
- **Law that would have caught it:** VC-001 needs a must_fail file per V code, which is what found it. A law "every item of a module makes obligations or a V0011" would catch the class. It is now part of VC-001's statement.
- **Mitigation for the class:** what a later wave proves is recorded by lowering and reported, item by item, as expressions and statements already were. A new item kind that lowering skips must add a `Deferred`.

### BUG-0028: LeakSanitizer reported a leak inside libz3 when the machine was loaded
- **Found:** 2026-11-19, in the asan-ubsan suite during KEEL-039, while a mutation run was using the same two cores · **Severity:** S3 (a red sanitizer build without a bug in keel; in CI it would have flaked)
- **Symptom:** `smt/SMT-003` passed all 10,000 cases, then LeakSanitizer reported 3,800 bytes in 2 allocations, both from `memory::allocate` and `memory::reallocate` in libz3.so. Run again on an idle machine, it passed.
- **Root cause:** Z3 4.13 can leave memory from its own allocator when a check ends by timeout. SMT-003's checks have a 200 ms budget, and under load more of them time out. The allocation is Z3's, not keel's: every keel context is deleted (`Z3_del_context`), and the stack has no keel allocation.
- **Fix:** `tools/ci/lsan.supp` suppresses leaks whose allocation is inside libz3.so only, and the asan-ubsan test preset uses it (LSAN_OPTIONS). Leaks in keel's own code are still reported.
- **Regression test:** none can force the timeout path deterministically. The asan-ubsan suite under load is the check.
- **Law that would have caught it:** none: no keel law is wrong here.
- **Mitigation for the class:** third-party leaks are suppressed by module, never by function or pattern broad enough to hide keel's own. Each suppression line says why it is there.

### BUG-0027: `keel -C <dir>` accepted a directory that does not exist
- **Found:** 2026-11-19, during KEEL-038 mutation testing: a directory named `--quiet` appeared in the build tree, made by `keel prove -C --quiet <file>` from DRV-001's random command lines · **Severity:** S3 (a mistyped `-C` ran somewhere unintended; with the proof cache, keel then created the directory)
- **Symptom:** `keel -C /nonexistent prove /abs/add.kl` proved and exited 0. With an absolute file path nothing read the directory, so nothing noticed. From KEEL-038 on, the cache's `create_directories` made `/nonexistent/.keel/cache/proofs`.
- **Root cause:** `-C` only appended to the base path. keel(1) says "run as if started in `<dir>`", which needs `<dir>` to exist, but nothing checked it, and no test passed a missing directory.
- **Fix:** each `-C` must name an existing directory, or keel exits 2 with "`-C`: no such directory". keel(1) says so.
- **Regression test:** `driver/-C must name an existing directory, which nothing creates`.
- **Law that would have caught it:** DRV-001 generates `-C` with arbitrary words. It checks exit codes and messages, not side effects, so it saw nothing wrong.
- **Mitigation for the class:** the driver tests and laws now run each process in its own fresh directory, so a file or directory any test creates is no longer in the build tree, and no test can depend on what another left behind.

### BUG-0026: `keel fmt` printed the type `& &u8` as `&&u8`, which does not parse
- **Found:** 2026-11-18, by `fuzz_replay_parse` (KEEL-024, before merge), on the new HIR golden input once it was a fuzz seed · **Severity:** S2 (fmt turned a valid file into one that does not parse, against FMT-001's promise)
- **Symptom:** `fn first(r: & &u8)` formatted to `fn first(r: &&u8)`, then failed with P0002.
- **Root cause:** keel-fmt(1) rule 9 (a space between two prefix operators) was applied to `& &x` in expressions but not to reference types. No law saw it because the AST generator never made a reference to a reference.
- **Fix:** the type printer puts a space between `&` and an inner `&`, and so does the HIR type printer, so messages show what can be written.
- **Regression test:** `parse/PARSE-001` with `& &u8`, `&mut &[u32]` and `& &mut u16` in the generator's types, which fails with the fix removed (mutant Q31).
- **Law that would have caught it:** PARSE-001, once its generator covered the shape.
- **Mitigation for the class:** when a ticket adds a type or expression form, the generators get it in the same change. `fuzz_replay_parse` caught this only because new regress inputs become seeds.

### BUG-0025: `0usize` and `7isize` were typed `i32`
- **Found:** 2026-11-18, while writing a KEEL-024 test (`for i in 0usize..=3` gave a `usize` index error) · **Severity:** S2 (a correct program failed to compile; the lexer had accepted the literal)
- **Symptom:** `let x: usize = 0usize` was "expected `usize`, found `i32`".
- **Root cause:** the checker's `parse_int` split the suffix at the **last** `u` or `i` in the text. `usize` and `isize` contain an `i` of their own, so the "suffix" was `ize`, which names no type, and the literal fell back to unsuffixed. The lexer's own check was right, so nothing reported it. KEEL-021's tests used `u8`, `i8` and `u64` suffixes only, and the typed generator makes no suffixed literals.
- **Fix:** split at the first `u` or `i`. No digit, in any base, is either letter.
- **Regression test:** `types/literals: every suffix is its type, usize and isize too (BUG-0025)` + mutant Q15.
- **Law that would have caught it:** none yet. A law that every suffixed literal has its suffix's type would; the generator for it is a follow-up for the literal table (KEEL-021's `fits` already covers values).
- **Mitigation for the class:** one implementation of a lexical rule. The checker re-parses what the lexer already parsed; it should take the suffix from the token. Noted in OPEN_QUESTIONS.

### BUG-0023: One wrong type produced two or three messages
- **Found:** 2026-11-18, by TC-002 (KEEL-021, before merge) · **Severity:** S3 (noise; keel-errors(7) promises one message per mistake)
- **Symptom:** in `(if d { true } else { 0 }) as i32`, both the branch and the cast were reported. In `true == (if c { 0 } else { 0 })`, every literal was. `var b = true` then `b += 1` reported the place and the value.
- **Root cause:** after a mismatch, the checker went on with a real type instead of the poisoned `Error` type, and checked the second `if` branch against an expected type the first had already shown to be wrong.
- **Fix:**
  - a branch that does not fit makes its `if` an `Error`;
  - a `then` that does not fit stops the `else` from being checked against the same type;
  - a compound assignment to a non-integer does not check its value;
  - a suffixed literal the lexer rejected (L0004) is not reported again.
- **Regression test:** `types/TC-002` + mutations M12, M14, M19, M20, and the unit tests that count messages.
- **Law that would have caught it:** TC-002, which did, three times with three different shapes.
- **Mitigation for the class:** "one mistake, one message" is a law now, not a review point. Every new rule that reports must say what type it leaves behind.

### BUG-0022: `if c { 0 } else { n }` was rejected unless `n` was an i32
- **Found:** 2026-11-18, by TC-001 (KEEL-021, before merge) · **Severity:** S2 (a correct, natural program failed to compile)
- **Symptom:** with `n: u64`, the `if` took the type of its first branch, a bare `0` that defaults to `i32`, and then reported the `u64` branch.
- **Root cause:** the literal rule ("takes the type its place expects") only covered literals, not expressions made of them, so an `if` or block of literals defaulted before it met the type it should have taken.
- **Fix:** keel-types(7) first: anything made only of literals (`(1 + 2)`, `{ 0 }`, `if c { 0 } else { 1 }`) takes its type from what it meets. The checker's `is_flexible` covers all of them, and every place that picks a side (operands, `if` branches, chains) checks the flexible side against the other.
- **Regression test:** `types/TC-001` + mutations M2, M3.
- **Law that would have caught it:** TC-001, which did. The unit tests had only tried `1 + x`, the case the first rule was written for.
- **Mitigation for the class:** test a rule on the things it composes with, not only on its first example. A generator does that without being asked.

### BUG-0021: A name defined twice resolved to whichever definition came first
- **Found:** 2026-11-18, by RES-001 at 2 000 cases (KEEL-020, before merge) · **Severity:** S2 (the meaning of a program depended on the order of its items, which keel-modules(7) says never matters)
- **Symptom:** with `const io` and `fn io` in one module, a pattern `io` referred to the const when the const came first (a value to match) and bound a new variable when the fn came first.
- **Root cause:** "first definition wins" after N0002 was a convenience, and convenient choices that depend on order break the one property the resolver promises.
- **Fix:** keel-modules(7) first: a name defined twice refers to neither definition until it is fixed, and its uses get no further errors (N0002 already says what is wrong). In the resolver, such names are `ambiguous_`; a use gets an invalid DefId that is not deferred.
- **Regression test:** `resolve/RES-001`, now in its strict form (every use, no exceptions for duplicates) + mutation Q2.
- **Law that would have caught it:** RES-001, which did. A first draft of the law skipped duplicated names "because first-wins is order by design". That excuse was the bug.
- **Mitigation for the class:** when a law needs an exception, ask whether the exception is the defect. Here it was.

### BUG-0020: A `>>` with one type argument list open left a `>` owed to the next item
- **Found:** 2026-11-18, by PARSE-009 at 100 000 cases (KEEL-017, before merge) · **Severity:** S3 (only after a mistake; another item's tree changed)
- **Symptom:** in `Map<u8, Option, u64>>`, `>>` closed `Map<` and set "one more `>` owed". Nothing was open to take it, so the next `Option<u32>`, in another item, closed at once and lost its argument.
- **Root cause:** the parser split `>>` into two closers without checking that two lists were open.
- **Fix:** `>>` closes two levels only when at least two are open (`angle_depth_`); otherwise it is the P0002 it looks like, consumed, with nothing owed.
- **Regression test:** `parse/PARSE-009` (the shape the generator found), the `>>` cases in `parse/W3: struct, enum, type, impl and test items, self, type arguments` + mutation X5.
- **Law that would have caught it:** PARSE-009, which did, but only at 100k. The 10k CI run missed it, which is why the 100k run before merge stays in the Definition of Done.
- **Mitigation for the class:** parser state that outlives one construct (owed tokens, flags) is suspect. Each piece is now either scoped to an RAII guard (`StructLits`) or checked against the depth it belongs to.

### BUG-0019: Deleting an impl's `}` made every item after it a member of the impl
- **Found:** 2026-11-18, by PARSE-009 (KEEL-017, before merge) · **Severity:** S3 (recovery; one mistake changed every later item)
- **Symptom:** `impl Show for Point {` with its `}` deleted, then `enum Shape {}`: no error until end of file, and `Shape` parsed as a member of the impl.
- **Root cause:** a design gap. Blocks end at any item line (KEEL-015), but `fn` lines belong inside an impl, so nothing told a member from the next top-level item.
- **Fix:** a language rule, written into keel-syntax(7) first: an impl's items are indented, and an item in the first column ends the impl with one P0002 ("expected `}` to close the impl", with a hint). keel-fmt already writes impls this way. The `}` such an impl leaves behind is consumed without a second message. The lexer records `first_column` (read through `lex::in_first_column`, NL-002).
- **Regression test:** `parse/an impl's items are indented: one in the first column ends it, with one message`, `lex/in_first_column: a token with nothing before it on its line` + mutations X8, X9, X17.
- **Law that would have caught it:** PARSE-009, which did.
- **Mitigation for the class:** every construct that can hold items needs its own answer to "where does it end, if its closer is lost?". Traits (KEEL-031) inherit this rule.

### BUG-0018: A type ending in `>` joined the next line on
- **Found:** 2026-11-18, by PARSE-001 (KEEL-017, before merge) · **Severity:** S2 (correct, canonical programs failed to parse)
- **Symptom:** `struct P {` / `x: Option<u8>` / `y: u8` / `}` gave P0002, and so did `type Port = Option<u32>` followed by `fn a() {}`.
- **Root cause:** the newline rule (keel-lexical(7)) continues a line that ends with an operator, and the lexer cannot tell a closing `>` from greater-than.
- **Fix:** two rules, both in keel-lexical(7) first. A line starting with an item keyword always starts a new statement (no correct program continues an expression into `fn`). Between the elements of a braced list, a line break separates even after `>`. The lexer, the independent newline oracle (tests/harness/nl_oracle.h) and the parser changed together.
- **Regression test:** `lex/NL-001` (the oracle changed with the rule), `parse/W3: struct, enum, type, impl and test items, self, type arguments` + mutations X6, X7.
- **Law that would have caught it:** PARSE-001, which did, once the generator produced type arguments.
- **Mitigation for the class:** each new token in a type position gets the question "does it end a line as an operator would?". `>` was the first; `|` in or-patterns (W5) will be next.

### BUG-0017: A match arm on its own line hung the parser
- **Found:** 2026-11-18, by `fuzz_replay_parse` on the committed corpus (KEEL-017, before merge) · **Severity:** S1 (a hang breaks totality, PARSE-003)
- **Symptom:** any `match` with arms on separate lines (`binary_search.kl`, `door.kl`, the tour) never returned.
- **Root cause:** `path()` insisted that its first segment be on the current line. An arm's pattern starts a line, so `pattern()` reported an error and consumed nothing, and the new arm loop had no progress assertion.
- **Fix:** `path(at_line_start)` for patterns. Every new list loop asserts progress, and a broken element that consumes nothing ends the list instead of being retried.
- **Regression test:** `fuzz_replay_parse`, the match cases in `parse/W3: struct literals, match and patterns, casts take a plain path` + mutation X19 (caught by the progress assertion, not by a timeout).
- **Law that would have caught it:** PARSE-003, which did, through the corpus replay. The assertion turns the next such slip into a crash with a message instead of a hang.
- **Mitigation for the class:** the KEEL-012 rule "every loop asserts progress" was followed by habit, not checked. Code review for a parser loop now asks for the `KEEL_ASSERT`.

### BUG-0016: Unbounded recursion: deeply nested input would overflow the stack
- **Found:** 2026-11-17, by clang-tidy's `misc-no-recursion` on the new parser (KEEL-012, before merge) · **Severity:** S1 (a crash on a hostile or generated file; breaks totality, PARSE-003)
- **Symptom:** none yet. Recursive descent recurses once per nesting level, so `fn f() = (((…1…)))` with 100 000 levels would exhaust the stack. The fuzzer could not find it, because `-max_len=4096` cannot nest deeply enough.
- **Root cause:** a design omission. Nothing bounded recursion depth.
- **Fix:** a nesting limit of 256 in `expr()`, `block()` and `if_expr()` (where `else if` chains recurse), with the new code **P0006**, reported once; the over-deep region is skipped by bracket balance, so the enclosing levels unwind cleanly. Recursion elsewhere (the AST walker) is bounded by the tree the parser can build.
- **Regression test:** `regress/parse/P0006.ktest` (100 000 parentheses), `parse/P0006: deep nesting is reported once, without exhausting the stack` + mutation P21.
- **Law that would have caught it:** PARSE-003, with an input shape fuzzing does not reach. Hence a test that targets depth directly.
- **Mitigation for the class:** treat a `misc-no-recursion` warning as a question: what bounds this recursion? Every recursive function needs an answer, written next to its NOLINT.

### BUG-0015: Statement recovery could make no progress at the start of a line
- **Found:** 2026-11-17, by an assertion added while checking whether the block loop's progress guard was dead code (KEEL-012, before merge) · **Severity:** S3 (the guard covered it; but recovery was wrong)
- **Symptom:** `{ <newline> ) <newline> … }`: the bad `)` begins a line, `sync_statement()` saw the line break before it and stopped without consuming anything. Only the block loop's "bump if nothing was consumed" guard kept the parser moving.
- **Root cause:** sync treated "at a break" as "at the end of the statement" even when the break was the one *before* the statement.
- **Fix:** syncing from a statement's first token always skips that token first. Both progress guards are now asserted invariants, not silent patches.
- **Regression test:** `parse/one mistake gives one diagnostic, and lexer errors are not repeated` (the `)` case) + mutation P20.
- **Law that would have caught it:** PARSE-003 with the invariant asserted; the property tests found it at once.
- **Mitigation for the class:** a defensive guard hides bugs. Assert the invariant in checked builds and keep the guard only for release.

### BUG-0014: Nodes starting with an empty error node were not nested in their own spans
- **Found:** 2026-11-17, by law PARSE-002 (after 5 499 and 29 464 random cases, two shapes) (KEEL-012, before merge) · **Severity:** S2 (wrong spans after a syntax error: misplaced carets, and the LSP would map positions wrongly)
- **Symptom:** in `fn x=` / `<`, the binary `<` started at the operator (2:1) while its empty error operand sat at the end of the previous line (1:6). Same for an expression statement whose expression failed and whose recovery skipped tokens.
- **Root cause:** spans began at "the current token when the rule started", but an empty error child is placed at the end of the *previous* token, which is earlier.
- **Fix:** a node whose first child is an expression (binary, chain, call, field, assignment, expression statement) starts where that child starts; a node that consumed nothing shares its error child's empty span.
- **Regression test:** `parse/an operator node starts at its first operand, even an empty error`, the two inputs in `tests/fuzz/parse/regressions/` + mutations P11, P16.
- **Law that would have caught it:** PARSE-002 did. The second shape needed 29 464 cases, which is why the laws ran at 200k before merge, not only at the 10k CI setting.
- **Mitigation for the class:** derive a node's span from its children where possible, not from a cursor position remembered earlier.

### BUG-0013: An operator at the very end of a file produced a token past the end of the file
- **Found:** 2026-11-17, by law LEX-001 in its first 3 random cases (KEEL-010, before merge) · **Severity:** S1 (out-of-bounds span: the first `SourceMap` lookup on it aborts; a fuzzer would find it in seconds)
- **Symptom:** lexing `/` gave a `Slash` token spanning bytes 0 to 4 of a 1-byte file.
- **Root cause:** longest match tried lengths 4, 3, 2, 1 with `src.substr(pos, len)`. Near the end of the file `substr` returns *fewer* bytes than asked, so `"/"` matched the table entry `"/"` while `len` was still 4, and the token was emitted with length 4.
- **Fix:** the longest length tried is `min(4, bytes left)`, so the candidate always has exactly `len` bytes.
- **Regression test:** `lex/operators at end of file stay inside the file (BUG-0013)` + mutation X1 (also caught by `lex/LEX-001`, `lex/LEX-002`).
- **Law that would have caught it:** LEX-001 did. Written before the code, its independent oracle checks every span against the file.
- **Mitigation for the class:** `std::string_view::substr` clamps silently. When a length matters, compare it with what is left first, and let a coverage law check every span.

### BUG-0012: Fuzz targets compiled `KEEL_ASSERT` out while the library compiled it in
- **Found:** 2026-11-17, by clang-tidy on the new fuzz targets (KEEL-009): `suspicious usage of 'sizeof(sizeof(...))'` in `support.h`, which only appears when `KEEL_ASSERTIONS` is 0 · **Severity:** S2 (fuzzing with assertions silently off; an ODR violation between translation units)
- **Symptom:** none at runtime. Inline functions from `support.h` were compiled with assertions in `keel_support` and without them in the fuzz targets.
- **Root cause:** `KEEL_ASSERTIONS` came from `keel_core_options`, linked PRIVATE to libraries. Consumers had to add the define themselves: `keel_add_tests` did, new executables did not, and `#if KEEL_ASSERTIONS` quietly reads an undefined macro as 0.
- **Fix:** `keel_support` exports `KEEL_ASSERTIONS` as a PUBLIC definition, so every consumer gets the library's value. `support.h` now **`#error`s if the macro is undefined**. The per-test workaround in `keel_add_tests` is gone.
- **Regression test:** compiling any TU against `support.h` without linking `keel_support` fails to build (checked by hand; the error is the test).
- **Law that would have caught it:** "a header's configuration macros are usage requirements of its library". Enforced by the `#error`.
- **Mitigation for the class:** configuration a header reads must be exported by the target that owns the header, and an undefined configuration macro is an error, never a default.

### BUG-0011: Ledger row named tests that do not exist
- **Found:** 2026-11-17, by the first run of `ledger_is_consistent` (KEEL-006) · **Severity:** S3 (documentation drift in the assurance record)
- **Symptom:** `LEDGER-005: DIAG-007 (line 40): no ctest test named 'color.ktest'` (and `json.ktest`).
- **Root cause:** when the goldens moved to ktest (KEEL-005), the row was written with abbreviated names. Nothing checked the ledger against reality.
- **Fix:** the row names `regress/diag/color.ktest` and `regress/diag/json.ktest`.
- **Regression test:** `ledger_is_consistent` (LEDGER-005).
- **Law that would have caught it:** LEDGER-005, added in this ticket.
- **Mitigation for the class:** the ledger is now checked on every build.

### BUG-0010: `%{python}` expanded to an empty string in every ktest file
- **Found:** 2026-11-17, when the first ktest files to use `%{python}` ran (KEEL-006) · **Severity:** S2 (latent; any test using it would fail confusingly)
- **Symptom:** `sh: 1: …/check_ledger.py: Permission denied`. The command began with the script path because `%{python}` was empty.
- **Root cause:** in `tests/CMakeLists.txt`, `KEEL_KTEST_DEFS` used `${Python3_EXECUTABLE}` before `find_package(Python3)` had run. CMake expands unset variables to nothing, silently.
- **Fix:** `find_package(Python3)` moved above the definitions. **ktest now rejects `-D name=` with an empty value**, so any future unset variable fails with a clear message.
- **Regression test:** `ktest_self_test` ("empty -D value"), plus every ledger fixture test.
- **Law that would have caught it:** "every substitution has a non-empty value", now enforced by ktest itself.
- **Mitigation for the class:** make silent configuration failures loud at the point of use.

### BUG-0009: The documented ktest command did not work
- **Found:** 2026-11-17, by running the commands just written into `tests/README.md` before shipping (KEEL-005) · **Severity:** S2 (documentation sends users into a failure)
- **Symptom:** `ktest -D diag_fixture=build/dev/... tests/regress` reported `0 passed, 3 failed` with exit 127, while `ctest -L regress` passed.
- **Root cause:** ktest runs commands inside `%t`, so a *relative* path in a `-D` value points nowhere. ctest passes absolute paths, which is why every automated test was green. The README and the ktest(1) example both used the relative form.
- **Fix:** both docs now use `$PWD/...`. ktest(1) states that `-D` values are literal and must be absolute paths. ktest prints a hint on exit 127 (self-test fixture `fail_not_found`).
- **Regression test:** `ktest_self_test` checks the hint.
- **Law that would have caught it:** *every command in the docs is executed before it ships.* Manual examples will be extracted and run automatically (KEEL-007). Until then, running documented commands is part of the Definition of Done.
- **Mitigation for the class:** Definition of Done now says "commands you wrote into docs were run".

### BUG-0008: ktest's output-order check passed against a reversing runner
- **Found:** 2026-11-17, by mutation testing (KEEL-005, mutation K9) · **Severity:** S2 (a guardrail could not detect the bug it targets)
- **Symptom:** replacing ktest's `std::sort` of test paths with `std::reverse` left the self-test green.
- **Root cause:** the checker passed the fixtures in reversed order, and reversing them again produced path order.
- **Fix:** the checker passes a *rotated* order. Neither "no sort" nor "reverse" turns that into path order.
- **Regression test:** `ktest_self_test` (the `-j` determinism block). Mutations K9 and K9b are now caught.
- **Law that would have caught it:** KTEST-002 was stated, but its test input was chosen badly.
- **Mitigation for the class:** the rule "inputs must not be shaped like the bug's output" is now in `tests/README.md`, next to the BUG-0005 rule.

### BUG-0007: Human diagnostics pointed the `-->` line at a secondary label
- **Found:** 2026-11-17, by reading the first human golden file line by line (KEEL-004) · **Severity:** S2 (wrong diagnostic location shown)
- **Symptom:** for V0003 with a label on line 3 and the primary span on line 7, the header said `--> src/ring.kl:3:5`, the label, instead of `7:12`.
- **Root cause:** the snippet header used the first mark after sorting by offset, not the primary mark.
- **Fix:** the `-->` line uses the primary mark in that file, if there is one.
- **Regression test:** `tests/regress/diag/human.ktest` and `color.ktest` (originally `diag_golden_*`, migrated in KEEL-005). The accepted goldens show `7:12`.
- **Law that would have caught it:** "the `-->` location of a diagnostic's first snippet equals its primary location" is now stated in keel-diagnostics(5) and covered by the goldens. A property version is planned when `ktest` lands.
- **Mitigation for the class:** **golden files are reviewed by reading them, never accepted blind.** This was added to `tests/README.md`. A golden generated from buggy output makes the bug look correct.

### BUG-0006: ASan/UBSan builds fail to link once a library has a virtual class
- **Found:** 2026-11-17, running the `asan-ubsan` preset for KEEL-004 · **Severity:** S1 (the `linux-asan-ubsan` CI job would be red)
- **Symptom:** `undefined reference to 'typeinfo for keel::JsonRenderer'` when linking test executables.
- **Root cause:** UBSan's `-fsanitize=vptr` makes RTTI-enabled code (the tests, because RapidCheck needs RTTI) reference the `typeinfo` of polymorphic types it uses. The compiler libraries are `-fno-rtti` (ADR-0010), so no `typeinfo` exists. KEEL-003 had no virtual classes, so this stayed hidden until `DiagSink`.
- **Fix:** `-fno-sanitize=vptr` whenever UBSan is on (`cmake/KeelOptions.cmake`). The check cannot work on RTTI-free code anyway. All other UBSan checks stay enabled.
- **Regression test:** the `asan-ubsan` preset, which is the CI job `linux-asan-ubsan`.
- **Law that would have caught it:** none needed. CI catches it. It was found locally because every preset runs before a ticket is marked done.
- **Mitigation for the class:** ADR-0010 now has a known interaction, recorded here and in the CMake comment.

### BUG-0005: Interner ownership law was vacuous
- **Found:** 2026-11-17, by mutation testing (KEEL-003, mutation M5) · **Severity:** S1 (a guardrail silently did not guard a memory-safety property)
- **Symptom:** an `Interner` that stored a `string_view` into the caller's buffer, instead of copying it into its arena, passed every unit test and law.
- **Root cause:** every test interned from storage that outlived the check and never changed: string literals, or RapidCheck's own argument. A dangling view still read the right bytes.
- **Fix:** SUP-001 now overwrites the caller's buffer after interning and checks both `str()` and re-interning. There is also a matching unit test, "Interner: owns its copy of the text".
- **Regression test:** mutation M5 is now killed by both.
- **Law that would have caught it:** SUP-001 as now stated.
- **Mitigation for the class:** when a law covers storage or ownership, its generator must change or destroy the caller's data after handing it over. Added to `tests/README.md`.

### BUG-0004: Release builds with GCC fail on a `-Wnull-dereference` false positive
- **Found:** 2026-11-17, running the `release` preset for KEEL-003 · **Severity:** S1 (the release build is broken; CI job `linux-gcc-release` would be red)
- **Symptom:** `basic_string.h:1072: error: potential null pointer dereference [-Werror=null-dereference]` at `-O3`, inside libstdc++ while compiling the property tests.
- **Root cause:** GCC's `-Wnull-dereference` is computed after optimization. Inlined standard-library code produces paths GCC cannot prove non-null, so the warning depends on the optimizer and the GCC version, not on our code.
- **Fix:** `-Wnull-dereference` now applies to Clang only (`cmake/KeelOptions.cmake`). Clang's version is front-end based and stable.
- **Regression test:** the `release` preset build, which is the `linux-gcc-release` CI job.
- **Law that would have caught it:** none was needed. CI catches it. It was found locally first because every preset is run before marking a ticket done.
- **Mitigation for the class:** warnings that depend on the optimizer stay out of `-Werror` sets for GCC.

### BUG-0003: FindZ3 lost the version of Z3 installs that ship a CMake config package
- **Found:** 2026-11-17, while preparing the macOS CI job (KEEL-002) · **Severity:** S1 (the build is impossible on Homebrew and on source installs)
- **Symptom:** configuring against a Z3 that provides `Z3Config.cmake` fails with `Could NOT find Z3 (missing: Z3_VERSION)`.
- **Root cause:** in the config branch, `set(Z3_VERSION ${Z3_VERSION_STRING})` ran unconditionally. Z3's config sets `Z3_VERSION` (from `Z3ConfigVersion.cmake`) but not `Z3_VERSION_STRING`, so the line *unset* the version it was meant to provide. KEEL-001 only exercised the pip path, so this branch had never run.
- **Fix:** keep `Z3_VERSION` from config mode, and fall back to `Z3_VERSION_STRING` only if it is empty.
- **Regression test:** `z3_found_via_config_package` configures a probe against a generated fake config package (version 4.99.0). It was confirmed to fail on the old code.
- **Law that would have caught it:** none was stated: *"every supported install method is exercised by a test"*. Added as BUILD-002.
- **Mitigation for the class:** branches for other platforms or package managers get a simulated test the day they are written, not the day their CI job first runs.

### BUG-0001: Layer-table checks crash in CMake script mode
- **Found:** 2026-11-17, by the first run of the new smoke tests (KEEL-001) · **Severity:** S2 (a check gave the wrong result)
- **Symptom:** `layer_table_is_acyclic` and the dependency checks failed with `if given arguments: "NOT" "dep" "IN_LIST" "below" Unknown arguments`. The same code worked during configure.
- **Root cause:** `cmake -P` runs with no policy version, so `IN_LIST` (policy CMP0057) is unavailable. The main project sets policies through `cmake_minimum_required`, which hid the problem.
- **Fix:** `tests/smoke/layering/layer_checks.cmake` begins with `cmake_minimum_required(VERSION 3.25)`.
- **Regression test:** the three `layer_*` script tests themselves.
- **Law that would have caught it:** LAYER-001 did, on its first run. That is the argument for writing the law before the implementation.
- **Mitigation for the class:** rule for `tools/` and `tests/`: every CMake script entry point starts with `cmake_minimum_required`.

### BUG-0002: Upward-include law passed even when the layering was broken
- **Found:** 2026-11-17, by mutation testing (KEEL-001) · **Severity:** S1 (a guardrail silently did not guard)
- **Symptom:** after adding `target_link_libraries(keel_lex PRIVATE keel_proof)`, an upward link that bypasses `keel_add_library`, the test `layer_upward_include_fails` still passed.
- **Root cause:** the probe was compiled as a *consumer* of `keel_lex`. Private dependencies do not propagate include paths to consumers, so the probe never saw what `keel_lex`'s own sources see.
- **Fix:** the probe is now an object library compiled with `$<TARGET_PROPERTY:keel_lex,INCLUDE_DIRECTORIES>` and `$<TARGET_PROPERTY:keel_lex,LINK_LIBRARIES>`, which is exactly the library's own environment.
- **Regression test:** mutation 2 is recorded in DEVLOG 2026-11-17. It becomes an automated mutation lane in KEEL-044.
- **Law that would have caught it:** a meta-law: *every guardrail test is mutation-tested once when written.* Added to the Definition of Done for test-only tickets.
- **Mitigation for the class:** test from inside the protected component, not from outside it.

## Mutation survivor triage

Survivors of mutation testing (KEEL-044, VC-002) are triaged line by line in `tests/proofs/mutation/triage.txt`, not here: the `proofs` lane fails on an untriaged survivor and on a stale line, which keeps that file exact. A survivor is either *equivalent* (it behaves as the original) or *weak* (the spec does not pin the code). A weak one is a spec to strengthen, not a bug in keel. A survivor that shows the **VC generator** proving something false is a bug: it gets an S0 entry here and a must_fail test.

At KEEL-044: 35 equivalent, 8 weak (`digits` 3 and `grid_sum` 4, which wait on Q-15/KEEL-041; `search` 1, whose spec allows any index holding the key on purpose). None showed a generator bug.

## Fuzz crash triage

When the nightly fuzz job fails (or `tools/ci/lane.sh fuzz <target>` finds something locally):

1. **Get the input.** The failed run has already filed a `fuzz-crash` issue with the input's hash, a preview and the reproduce command (one issue per distinct input; a recurring one gets a comment). Download the `crash-<target>` artifact it names. Locally the input is in `build/fuzz/artifacts/`.
2. **Reproduce:** `build/fuzz/tests/fuzz/fuzz_<target> <crash-file>`. The sanitizer report names the bug class and the location.
3. **Minimize:** `build/fuzz/tests/fuzz/fuzz_<target> -minimize_crash=1 -runs=100000 -exact_artifact_path=min <crash-file>`.
4. **Make it a regression test:** copy `min` to `tests/fuzz/<target>/regressions/<short-name>`. From then on every build replays it (`fuzz_replay_<target>`), so confirm it fails before the fix.
5. **Fix, then record** a `BUG-NNNN` entry below (severity S0 if a law was violated in a TCB component). Answer "which law would have caught it", because the fuzz target encodes a law and a stronger property test may be due.
6. **Never delete** a file in `regressions/`.
7. **Close the issue** with the commit that adds the regression input.

## Pre-emptive mitigations (bug classes we expect)

These are bug **classes** known from other verifiers and compilers. Each has a mitigation planned before the first bug of that kind appears.

| Class | Typical cause | Planned mitigation | Ticket |
|---|---|---|---|
| Unsound desugaring | Sugar lowered after safety obligations are collected | Desugar in HIR before VC gen. HIR validator rejects sugar nodes | KEEL-023, KEEL-032 |
| Missed overflow obligation | New operator added without a `defined()` case | `-Wswitch-enum` on operator kinds. must_fail test per operator | KEEL-033 |
| Trigger loops / timeouts | Quantifier instantiates itself forever | Auto-trigger validator. Timeouts reported as V0011 | KEEL-037 |
| Stale cache verdict | Cache key misses an input | Key includes normalized query + solver id/version/options. Cache-transparency law | KEEL-038 |
| Ghost leaks into exec | Spec value used in exec code | Mode checks (T0010) + exec-only validator after erase | KEEL-022, KEEL-052 |
| UB in generated C | Signed overflow or shift in emitted wrapping ops | Wrapping ops via unsigned. UBSan lane | KEEL-053, KEEL-058 |
| Solver bug | Z3 returns a wrong `unsat` | cvc5 cross-check nightly. Pinned version | KEEL-043 |
| Cascading parse errors | No recovery | Sync points and Error nodes | KEEL-015 |
