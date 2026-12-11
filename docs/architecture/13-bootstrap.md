---
title: Bootstrap and Self-Hosting
section: architecture
summary: From the C++ stage-0 compiler to a self-hosting Keel compiler that proves laws about itself.
---

# Bootstrap and Self-Hosting

## 1. Stages

```mermaid
flowchart LR
    s0["Stage 0: keel0, C++20 compiler (this repo, waves 0-6)"] -->|"compiles"| k1src["compiler written in Keel (keelc/*.kl)"]
    k1src --> s1["Stage 1: keel1 binary"]
    s1 -->|"compiles the same source"| s2["Stage 2: keel2 binary"]
    s2 -->|"compiles the same source"| s3["Stage 3: keel3"]
    s2 -.->|"must match byte for byte"| s3
    s2 -->|"emit C of itself"| seed["bootstrap seed: seed/keelc.c"]
    seed -->|"any C compiler"| s1b["keel1 without C++"]
```

- **Fixed point**: the C emitted by stage 2 and stage 3 must be identical. CI checks this on every pull request after wave 7.
- **Seed**: the generated C of the self-hosted compiler is committed to `seed/`. Building Keel from scratch then needs only a C compiler and Z3. The C++ compiler is retired once the seed has been stable for one release.

## 2. Language features required before self-hosting

The compiler needs more than the minimal systems core:

| Feature | Wave |
|---|---|
| Structs, enums, `match` | 3 |
| Generics, traits | 4 |
| `Vec<T>`, `Box<T>`, allocator | 4 |
| `HashMap<K,V>` (verified, open addressing) | 6 |
| Strings and string building | 6 |
| File I/O, process exit codes | 6 (done in W7: KEEL-110) |
| Calling Z3 through `extern "C"` | 5 |

Section 6 is the audit of what the compiler actually needs, and where each need stands.

## 3. Port order

The compiler is ported **stage by stage, with differential testing**. The C++ and Keel versions must produce identical output for each stage before the next stage is ported.

```mermaid
flowchart LR
    lex["lexer"] --> parse["parser"] --> resolve["resolver"] --> types["types"] --> own["ownership"] --> vc["VC gen"] --> cgen["C backend"] --> driver["driver"]
```

The lexer goes first. It is self-contained, and its laws (coverage, round-trip) become the **first laws proven about the compiler itself**.

## 4. Proving the compiler

After self-hosting, the RapidCheck properties written since wave 0 are rewritten as Keel `law`s and proven. Priority order follows the trusted base:

1. Lexer: coverage and round-trip.
2. Parser: termination on all inputs, span nesting.
3. Ownership validator: the no-aliasing invariant.
4. Eraser: exec output does not depend on ghost code.
5. VC generator: soundness lemmas for each `wp` rule, against a small reference semantics. This is the long-term goal and the hardest step.

## 5. Rules during the transition

- **Don't self-host too early.** Wave 7 starts only when the language has gone four weeks without a breaking syntax change.
- While both compilers exist, language changes land in C++ first. The Keel port follows within the same wave.

## 6. Gap audit (KEEL-110)

Done on 2026-11-27, against the C++ compiler as it stood after KEEL-095: 86 files, 44,349 lines. The counts are of uses in `compiler/`.

### What the compiler is made of

| Component | Lines | Its main data |
|---|---|---|
| types (checker, lowering) | 8,738 | a type table (interned `TypeId`s), per-expression types, the HIR it builds |
| own (KIR, borrows) | 4,806 | the KIR, a CFG of places, borrow sets |
| vc | 4,557 | the logic's hash-consed terms, obligations |
| driver | 4,516 | the pipeline, options, the cache, calls to the C compiler |
| hir | 2,582 | the HIR: arenas of nodes, side tables keyed by id |
| lsp | 2,404 | JSON-RPC, documents |
| parse, ast | 3,900 | an arena of nodes with `std::span` children |
| cgen | 2,323 | C text built in strings |
| logic, smt, proof | 3,343 | terms, Z3 through its C API, a thread pool |
| fmt, doc, diag, lex, resolve, support, erase | 7,500 | tokens, an interner, diagnostics, rendering |

The C++ is already arena-and-id shaped: nodes live in an arena, and the side tables are keyed by ids (`DefId`, `TypeId`, `LocalId`). That maps onto Keel as it is: a `Vec` of nodes per kind, `u32` ids, and enums that hold ids.

### What it needs, and where Keel stands

| C++ facility | Uses | In Keel | Status |
|---|---|---|---|
| `std::vector`, `std::span` | 820, 161 | `Vec<T>`, `&[T]` | have |
| `std::string`, `std::string_view` | 2,027, 551 | `StrBuf`, `str` | have |
| `std::to_string`, `snprintf`, `ostringstream` | 245 | `StrBuf.push_u64`, `push_i64` | **closed here** |
| `std::optional`, `std::variant` | 386, 16 | `Option`, enums with payloads | have |
| `std::unique_ptr`, arena nodes | 37 | index arenas (`Vec` + `u32`) | have, by design (below) |
| recursive types through a pointer | (every tree) | `Box<T>` does not break the cycle today | KEEL-129, not blocking |
| `switch` over node kinds | 130 | `match` | have |
| `std::unordered_map`/`set` keyed by integers | 48, 20 | `HashMap<K: Hash, V>` with Copy values | have |
| maps keyed by text: the interner, symbol tables | (most of `std::map`, `std::set`: 97, 123) | `str` is `Hash` and `Eq`, for views; std.intern owns the text | KEEL-128 (done) |
| map values that own memory | (many) | values must be Copy; ids into a `Vec` work around it | KEEL-132 |
| `std::sort` | 18 | `std.slice.sort` (`Ord`) | have; sorting text by `Ord` is KEEL-134 |
| lambdas, `std::function`, `virtual` | 229, 14, 17 | local helper functions, enums; no function types | KEEL-131 (Z3's error callback needs one) |
| files: read a source, write C | 136 | `std.fs` `read_file`, `write_file` | **closed here** |
| `main(argc, argv)`, exit status | 1 | `fn main(args: &[str]) -> i32` was documented, not built | **closed here** |
| running the C compiler, `getenv` | 2, 2 | nothing | KEEL-130 |
| console output | (all) | std.io's W1 built-ins | have; `read_line` and std.io in Keel: KEEL-127 |
| threads: the prover's pool, the LSP | 16 | nothing | KEEL-133; one thread until then |
| `std::chrono` timings | 23 | nothing | KEEL-133 |
| Z3 and cvc5 C APIs | 180 | `extern "C"`, raw pointers | have (KEEL-081) |
| templates | 21 | generics | have |
| `__int128` in the logic | (Int128) | no 128-bit integers | ports as two `u64`s, or `int` in specs only |

### Decisions (project lead)

- **Proof policy: safety proven, trusted code audited.**
  - **Proven everywhere:** termination, bounds and overflow, as `keel build` requires (it cannot skip proofs).
  - **Trusted code** is allowed only where it is audited, under a per-stage budget that `keel audit --max-trusted` enforces in CI on `keelc/`:
    - the lexer and parser: 0%;
    - the resolver, types and ownership: 1%;
    - the verifier, with its Z3 FFI: 5%;
    - cgen and the driver, which run processes and write files: 5%.
  - CI also runs the ported stages with `--paranoid`.
- **Trees are index arenas.** The AST, HIR, KIR and types are `Vec`s of nodes linked by `u32` ids, as the C++ arena is. Recursive types through `Box` (KEEL-129) come later and do not block the port.
- **The syntax is frozen from 2026-11-27, with no wait.** `tests/smoke/syntax-freeze/` pins 122 files' syntax trees (keel-syntax(7) STABILITY), and a breaking change needs its own approved ticket. The pins were rewritten once, on 2026-11-28 in KEEL-112, with the project lead's approval. That was a dump-format addition: `--dump-ast` now shows a call's `type-args`, and 7 hashes moved with it. With those lines removed, all 122 trees were checked identical to the old parser's. That replaces the four-week wait of section 5: the port starts now, and rule 5's "C++ first, the port follows" covers additive changes.

### Closed in KEEL-110

- **`StrBuf.push_u64` and `push_i64`.** Their contracts state the exact bytes, `decimal(n)` and `signed_decimal(n)`, and the bounds come from `pow10`.
- **std.fs, `read_file` and `write_file`.** They are Keel over five small C functions in the hosted runtime, and every loop is proven to end. The C functions' counts are checked again in Keel, not trusted.
- **The two `main` forms that were documented but not built:** `fn main() -> i32` and `fn main(args: &[str]) -> i32`. The runtime checks that each argument is UTF-8, because a `str` must be, and exits with status 2 if one is not.
- **Two prover bugs the new code found** (BUG-0064):
  - a quantifier whose trigger had an `if` substituted into it (a `/` is one) made Z3 refuse the query; it now loses the trigger instead;
  - a part of a query that Z3 rejected crashed keel; it is now reported as V0011 with Z3's reason.

### Left open, each with a ticket

KEEL-127 (std.io in Keel), KEEL-128 (`Hash` and `Ord` for `str`), KEEL-129 (recursive types), KEEL-130 (std.process), KEEL-131 (function types), KEEL-132 (owned map values), KEEL-133 (threads and a clock). The ports that need them depend on them:
- KEEL-113 depends on KEEL-128 and KEEL-132;
- KEEL-114 depends on KEEL-131;
- KEEL-115 depends on KEEL-127 and KEEL-130.

The lexer port (KEEL-111) needs none of them.

## 7. The lexer in Keel (KEEL-111)

`keelc/` is a Keel package, and its first stage is the lexer: all of `compiler/lex`, in 2,074 lines over eight modules.

| Module | What it holds |
|---|---|
| `token.kl` | `Kind` (111 variants, generated from `lex.h`'s table), `Token`, spellings, the keyword table and the newline rule's token classes |
| `text.kl` | character classes, UTF-8 decoding, escapes, and the complaints about unexpected characters (curly quotes, a unicode minus) |
| `literal.kl` | integer suffixes, `parse_int`, and the string and byte decoders |
| `lex.kl` | the `Lexer`: one step per token, comments, words, punctuation, numbers with their L0004 checks, and string and byte literals |
| `newline.kl` | the newline rule (keel-lexical(7) NEWLINES): which line ends are statement ends, through a stack of open brackets |
| `diag.kl`, `out.kl` | diagnostics with their spans, labels, notes and help, written into a byte buffer |
| `main.kl` | `keelc-lex`, which prints the same dump as `tests/tools/keel_lexdump` |

**What is proven.** `keel build` proves all 1,156 obligations, so every build of keelc is checked: no index out of bounds, no overflow, every loop ends, and every function meets its contract. Nothing in keelc is trusted (`keel audit --max-trusted 0`). What it trusts is std's, which `keel audit --std` budgets. The contracts are about safety and about the small facts that callers need (`Lexer.new` starts at 0, a predicate's `ensures` states what it computes). The lexer's laws, coverage and round-trip (section 4), are not proven yet. They are LEX-001 and LEX-002, still checked by properties on the C++ lexer.

**What is tested.** The C++ lexer and the Keel one print the same dump (`ctest -L selfhost`):
- every token, with its span, line, column and newline flag;
- every comment, own-line or end-of-line;
- every L0001 to L0004 diagnostic, with its labels, notes and help;
- every string, byte and integer literal as the decoders see it.

The corpus is every `.kl` in the repository and every seed of the lex and parse fuzz corpora (2,235 files at KEEL-111), plus 2,000 inputs made from them by seeded random edits: bytes flipped, text spliced and cut short, invalid UTF-8, and literals past every limit. During the port, 19,000 more random edits found no difference. `lex-diff-control` checks that the comparison is not vacuous: an empty "lexer" must differ on every file.

**Speed.** `keelc-lex` takes 0.43 times as long as the C++ lexer (release build) over the same corpus, repeated five times: 1.76 million tokens. Keel's C is compiled with `-O1`. The C++ side also interns identifiers, which keelc does not do yet. The bench lane fails above 2x, and `bench/selfhost.json` keeps the trend, which the site's benchmarks page shows.

**What the port found.** Building keelc hit BUG-0066, a false alarm in the drop checker of assertion builds. A struct with a Copy field, one of whose other fields was borrowed, counted as partly moved. It was fixed in this ticket.

**Next.** The parser (KEEL-112) reads keelc's tokens. Then LEX-001 and LEX-002 become Keel laws about `Lexer.run` (section 4, item 1). Once keelc's parser exists, the C++ lexer can go.

## 8. The parser in Keel (KEEL-112)

keelc's second stage is the parser: all of `compiler/parse`, rule for rule, in three new modules of about 3,700 lines. `keelc` is one binary with a command per stage: `keelc lex FILE…` and `keelc parse FILE…`.

| Module | What it holds |
|---|---|
| `ast.kl` | the tree: one arena of nodes built bottom up with a stack. A rule marks the stack, parses its children, and closes them into a node, so every child's id is less than its parent's. A node is a tag, flags, a span, its first token, its children and its label, text written once into a shared buffer. A *hidden* node is in the tree but not the dump (a const parameter's type, the `Trait` of `impl Trait for T`, a struct literal's path) |
| `parse.kl` | the parser, with the same error recovery: one message per mistake, the `quiet` and last-error rules, resynchronizing at statements and items, and every P0001 to P0006 message, label and help |
| `dump.kl` | `keel check --dump-ast`'s output, from the tree: kinds spelled from tag and flags, `line:col` by SourceMap's rule |

**What is proven.** `keel build` proves keelc's 1,564 obligations, and nothing in it is trusted (5,359 code lines). Termination takes the most work, in two parts:
- **Recursion.** Every rule that can recur takes the nesting so far, `nd`, and passes `nd + 1` inside the constructs the nesting limit counts. So each recursive call decreases (256 − `nd`, rank), with the rank falling along calls at the same nesting (`expr` 9 < `open_expr` 10 < `primary` 16 < … < `item` 40). One same-depth cycle had to go: `primary` → `match` → `arm` → `pattern` → `pattern_literal` → `primary`. A pattern's literal now calls the literal rule directly, which is what it always reached.
- **Loops.** Every loop measures the tokens left, and breaks if an iteration consumed none. The C++ parser asserts that this never happens (PARSE-003), so the break can't change what is parsed. It also means no rule needs an `ensures` about the position.

**What proving found.** Three recursions in the C++ parser had no measure: types, patterns, and items inside impls and traits. Each could overflow the stack: BUG-0071, fixed in both parsers, now within the nesting limit.

**What is tested.** `tests/tools/frontdump.cpp` prints the C++ front end's tree and every diagnostic, the lexer's and the parser's, in the order reported. `keelc parse` prints the same (`selfhost/parse-diff.ktest`) on:
- every `.kl` of the repository and the fuzz seeds (2,236 files);
- 20 fixed inputs, the nesting limit in each place it applies among them;
- 2,000 seeded random edits, which now insert parser-shaped pieces too (keywords, arrows, brackets, `::<`, contracts).

During the port, 27,000 more edits at both stages found no difference. To make the comparison complete, `--dump-ast` now shows a call's type arguments (`type-args`), which it had left out. That moved 7 of the syntax freeze's pins (section 6), with the project lead's approval. The trees were checked identical otherwise.

**Speed.** `keelc parse` (lexing and parsing) takes 0.78 times as long as the C++ front end (release build) over the corpus, five times over: 1.23 million nodes. The bench lane gates both stages at 2x (SELF-005).

**An incident.** The new reference tool was first written over `tests/tools/parsedump.cpp`, an existing tool (`--parens`, `--print`) whose source had no other copy. It was rebuilt from its tests and its behaviour, and checked against the old binary on 13,386 runs: every repository and fuzz file, in six modes, plus bad arguments. The new tool is `frontdump`.

**Next.** The resolver (KEEL-113) reads keelc's tree. It will want typed access to nodes: accessors over the arena, not a second tree.

## 9. The resolver in Keel (KEEL-113)

keelc's third stage is name resolution: all of `compiler/resolve`, `keelc resolve --std DIR FILE…`. On 2026-12-01 the project lead split the original KEEL-113 three ways: the resolver here, the type checker (KEEL-136), the ownership checks (KEEL-137). What is proven stays safety and termination; agreement with C++ comes from a diff, as for the lexer and parser.

**The program.** As `keel check` builds it (compiler/driver/src/pipeline.cpp): the root file; the prelude, std.core, std.option and std.result; and each std module a module `use`s, transitively. keelc reads std from `DIR` rather than from sources compiled in; the C++ reference reads the same directory, so both resolve the same files.

**What the tree needs.** The parse dump spells many names inside labels (`fn f<T>`, `type P<>`, `pattern Shut()`), and drops some altogether: a generic's bounds. The resolver needs each name with its span, each path by segment, type and const parameters, and bounds. Two fields of a node carry names and paths: `name`, the token of the name a node declares or uses, and `segs`, a path's number of segments, which are the tokens `name`, `name + 2`, ... with a `.` between (the parser reads a path one name and one dot at a time, so this holds by construction). A pattern's `op` says which it is: a name or path, `P(...)` or `P { ... }`. What has no node of its own becomes a hidden one: `Generics` around an item's `TypeParam`, `ConstParam` (its type a child) and `Bound` nodes, and an `Ident` for each of a `use`'s braced names. Hidden nodes are not dumped, so the parse diff is unchanged.

**The port.** `resolve.kl` follows `Resolver` phase for phase: declare every module's items, resolve imports, find cycles (N0004), then walk each item with a stack of scopes. Modules are taken in name order, and definitions are made in the same order as the C++ resolver makes them, so a definition has the same number on both sides. Names are interned with std.intern; a scope is a run of (name, definition) pairs on one stack; an enum's variants and a struct's fields are runs of their own, which the definition points to. Suggestions use the same edit distance and the same limits.

**The reference.** `tests/tools/namedump.cpp` prints the C++ resolver's result for a file and a std directory, and `keelc resolve` prints the same:

```
module <name> <path>                 each module, in name order; the root's name is `(root)`
def <id> <module> <lo> <hi> <kind> <name> [pub] [ghost] [mut] [in <id>]
                                     every definition, by number; `-` for a definition with no
                                     place (built-in names, `Self`, an invariant's `self`)
use <module> <lo> <hi> -> <id> | deferred | twice
                                     every name use, in source order
diag <code> <module> <lo> <hi> <message>, then label, note and help lines, as frontdump's
                                     the resolver's diagnostics, in the order reported
```

Printing definitions by number checks the order they are made in, which the type checker will rely on. A use names its definition by number, so a use resolved to the wrong one of two same-named definitions shows.

**What is tested.** `selfhost/resolve-diff.ktest`: every `.kl` of the repository and the fuzz seeds as the root of a program, fixed inputs for each diagnostic and rule (`RESOLVE_EDGES` in tools/selfhost/lexdiff.py), programs over a std directory of their own for what the real one has none of (an import cycle, a nested module, a private item reached through an import: `FAKE_STD`), and 2000 seeded random edits, against namedump, byte for byte. `selfhost/lex-diff-control.ktest` shows the diff is not vacuous at this stage too. The bench lane gains `keelc resolve` against the C++ front end and resolver, with the same 2x gate.

**Outcome (2026-12-01).** `resolve.kl` is about 2,300 lines, every one proven for safety and termination with nothing trusted; the walk recurses on node numbers, which a child's is always below its parent's, with a rank per function for the calls on one node. It agreed with namedump on the whole corpus at its first run; 20,000 random edits found two differences, both fixed and kept as fixed inputs:

- **An attribute belongs to its item.** The C++ AST keeps an item's attributes in the item, so a syntax error in `@export(...)` silences the item's names (`has_errors`). keelc's tree has them as siblings before the item, and the resolver now counts them as the item's.
- **A test's name is bytes.** The interner takes `str`, and a test's string may not be UTF-8; its definition keeps the string's span and is printed from the source.

Two choices keep the proofs short: every table read is total (`getu`, `ent`: out of range reads as nothing), so no loop needs an invariant about a length that a call on `self` might change; and a module's scope is two runs, its declared names and its imported ones, since each phase visits the modules in order and appends to one array.

## 10. The type checker in Keel (KEEL-136)

**Scope.** compiler/types without lowering: checking items and bodies, literals and deferred variants, generics, bounds, traits and impls, method calls, the layout, linkage and trusted-code rules, modes (T0010, T0012) and exhaustiveness. About 6,500 lines of C++. Lowering to HIR is KEEL-138's, so this port's result is a typing, not a tree.

**The reference.** `tests/tools/typedump.cpp` loads a program as namedump does, resolves it, and checks it as `keel check` does: every module's items as one program, in load order (root, prelude, then each std module as it is found). It prints:

- each typed definition's type, by definition number;
- each typed expression's type and mode, by span, sorted;
- each method call's method and how it takes `self`;
- each generic call's type arguments;
- the checker's diagnostics, in the order reported.

A type is printed in full: an ADT or alias carries its definition's number (`Pair#57<u8, bool>`), a type parameter its index (`T@0`). So two types print alike only if they are the same type, and the two sides' internal type numbers can differ. `keelc check` prints the same, and `selfhost/check-diff.ktest` compares them.

**Types.** `keelc/src/types.kl` is `TypeTable`: types are hash-consed, so equal types share a number. A type's parts are interned before it, so every part's number is below its own. That bound is what each recursion over a type (substitution, stripping refinements) decreases.

**From the resolver.** The checker reads the resolver's result as the C++ checker reads `Resolution`:

- Each definition keeps the node that declares it (`decl`), which is `decl_of` in reverse.
- Each use keeps its span.
- A `Self` type keeps its trait or impl.

**The pieces.** `keelc/src/check.kl` follows types.cpp and modes.cpp function for function. One `Checker` walks the whole program as C++ `module()` does: declare each item and read its layout, then traits' signatures, then the rest, then sizes and bounds, then bodies with their attributes, then modes. Where the C++ keys a map by a node pointer, the checker keys a vector by the resolver's node slot. Per-definition facts are vectors by definition number. Lists that C++ keeps per entry (a struct's fields, an enum's variants, a call's type arguments) are runs into shared pools.

**Exhaustiveness.** `keelc/src/exhaust.kl` is exhaust.cpp: usefulness over a matrix of patterns. Spaces and patterns are nodes in pools, referred to by index, and a pattern `NONE` is `_`. A math `int` spans ±2^120, so the C++ uses `__int128`. Keel has no 128-bit integer, so `Int` keeps a value plus 2^127 as two `u64` halves, where unsigned order is numeric order.

**Proof.** Every function is proved safe and terminating, and nothing is trusted. Every walk over the tree takes a depth budget (`decreases dp`). Every walk over a type takes `FUEL`, since a type's parts are interned before it. Every vector read is total (`getu`, `adt_entry`, `impl_at`), because a call on `self` may change any length as far as the prover knows.

**Outcome.** About 9,800 lines (check, exhaust and types). `keelc check` agrees with typedump on every repository and fuzz-seed program (2,337), 65 fixed inputs and 2,000 seeded edits; about 19,000 more edits, over other seeds, agreed by the end of the port. It runs at 1.04x the C++ front end, resolver and checker's time. keelc now takes 14 to 17 minutes to build, nearly all of it keel's work on queries (KEEL-139), so ctest builds it once, as the fixture `selfhost/build-keelc`, and the diff tests share the binary. The diff found two crashes in the C++ checker, both fixed in both checkers: BUG-0080 (an impl of a trait whose own declaration has an error) and BUG-0081 (a member of `seq`, `set` or `map` that is not a call).

## 11. Lowering to HIR in Keel (KEEL-138)

**Scope.** compiler/types/src/lower.cpp and the HIR it builds (compiler/hir): items, members and their contracts, tests and laws, generic and impl instances, every expression, statement and pattern, `?`, `for` and chains, quantifiers and `seq`, `set` and `map` operations, trait operators, inline asm, and the layouts of `size_of` and `align_of`. It also covers the three checks that lowering makes itself: static assertions, an export's `requires` that C must be able to evaluate, and layouts inside generic instances. About 2,100 lines of C++. HIR validation (validate.cpp's checks, not its dump) is left for S7.3, with the passes that read the HIR.

**The reference.** `keel check --dump-hir FILE` as it is: no new tool. It prints the HIR (each function, const and predicate, and every instance, in the order lowering made them), then the diagnostics of the later stages. `keelc hir --std DIR FILE` prints the same dump and nothing for a program with errors. A program with errors before or during lowering has no HIR in C++ either, so lexdiff's `hir` stage cuts the reference's output at its first diagnostic and ignores both exit codes. keel's std is built into keel, so the stage reads the repository's std/, and has no programs over a std of their own.

**From the checker.** Lowering reads what the checker decided, as lower.cpp reads `TypeResult`. The keelc checker records, by node slot, what lowering needs beyond types and modes:

- which `seq`, `set` or `map` operation a call or operator is (`spec_op_of`, in HIR's numbering);
- which trait an `==` or `<` goes through (`trait_op_of`);
- the type of a `size_of` or `align_of` (`layout_type`);
- which `+` is pointer arithmetic (`ptr_add_of`);
- which functions are exported (`exported`).

The Checker's fields and methods are now public, so lowering calls the same queries the checker used.

**The pieces.** `keelc/src/hir.kl` is the HIR: expressions, statements, patterns, arms, locals, functions, consts and predicates in pools, with children as runs, and `Dumper`, which is hir::dump in Keel. `keelc/src/lower.kl` is one `Lowerer` that follows lower.cpp function for function. Lowering goes in a fixed order: every predicate first, over the items in load order, then the items, then the queued instances (the impl queue first, last in first out, then pending generic instances, last in first out), then the instances' invariants and their instances, then the layouts. An instance's number is the definition count plus the instances made so far, as in C++.

**Proof.** As for the checker: every walk over the tree takes a depth budget. Each instance carries its nesting depth, cut at 32 as C++ does. Each vector read is guarded, because a call on `self` may change any length as far as the prover knows. Nothing is trusted.

**Outcome.** About 3,000 lines (hir.kl and lower.kl). `keelc hir` agrees with `keel check --dump-hir` on every repository and fuzz-seed program (2,349), 71 fixed inputs (10 of them for lowering) and 2,000 seeded edits. It runs at 0.75x the time of `keel check --dump-hir`, which also checks ownership. The fixed inputs found two bugs in the C++ dump, both fixed: BUG-0082 (inline asm threw) and BUG-0083 (a test block or static assertion stopped the dump). The resolver's diff, over the grown fuzz seeds, found one in keelc: BUG-0084, a `use` repeated in a trait or impl reported as defined twice.

## 12. The ownership checks in Keel (KEEL-137)

**Scope.** compiler/own, about 4,800 lines of C++, in four parts, each diffed before the next is ported:

1. **The KIR:** own.cpp's lowering of each exec function to a control-flow graph, and its dump.
2. **Moves:** moves.cpp (O0001, O0007).
3. **Borrows and aliasing:** borrows.cpp (O0002 to O0006), and aliasing.cpp, the independent second check.
4. **Drops:** drops.cpp and dropcheck.cpp, which run on the program after erasure.

This section grows with each part. The first part is the KIR; the second, moves; the third, borrows.

**The reference.** `keel check --dump-kir FILE` as it is: each exec function's KIR, in the HIR's order, then the ownership diagnostics. lexdiff's `kir` stage cuts that output at the first diagnostic, as the `hir` stage does, so the diff compares the graph alone. The ownership diagnostics are what the later parts compare.

**From the HIR.** The KIR reads three things the HIR dump never printed, so keelc's HIR did not have them:

- **An asm operand's direction** (in, out or inout), one per kid in a pool of its own: an `out` place is written, an `inout` place is read and written.
- **A function's module**, for its title (`std.vec.push`): the module of its definition, or of its generic for an instance.
- **An instance's type arguments**, for its title (`id<i32>`): `Lowerer` now answers `source_of` and `instance_args` from the instances it made.

**The pieces.** `keelc/src/kir.kl` is the KIR, `Kir` (own.cpp's Lowerer, function for function), and `KDump` (its Dumper). A body keeps its lists as runs of its pools: a place's projections, an rvalue's operands, a call's arguments. Each run is committed whole, so a nested expression never splits one. Statements are kept in the order they were made, each with its block, and grouped by block when the body is finished. Then the blocks no jump reaches are dropped and the rest renumbered, as C++ prunes them. Scopes are one stack of locals with each scope's start, which gives the same `dead` order as C++'s vector of vectors.

**Proof.** As for lowering: every walk takes a depth budget, and every vector read is guarded. Nothing is trusted.

**Outcome of the KIR.** About 1,500 lines (kir.kl). `keelc kir` agrees with `keel check --dump-kir` on every repository and fuzz-seed program (2,350), 74 fixed inputs (3 of them for the KIR) and 2,000 seeded edits. Each of five mutants (an inout not read, scopes ended in written order, a block's value left in its local, unreachable blocks kept, `||` branching like `&&`) makes the diff fail. The bench lane gates it at 2x the time of `keel check --dump-kir`, which has not been measured yet: that needs a release build.

**Spans.** The move check's diagnostics point into the source, and neither the HIR dump nor the KIR dump prints a span, so keelc's HIR had none. Every HIR node now carries one: each expression, statement, pattern, arm, local and function, given as lower.cpp gives it.

- **An AST node's span**, for most nodes.
- **A name's token**, for the local of a binding, a parameter's binder in a quantifier, a `let` and a `for`.
- **An operator's token**, for the method a trait operator calls (`a < b` on an `Ord` type). keelc's Binary node keeps its left side's token, so the operator is the first token at or after the left side's end.
- **The whole expression or statement**, for what lowering builds from it: `?`, a comparison chain's shared operands, a `for` loop's bounds, step and invariant.

The KIR passes them on as own.cpp does, on each statement, operand, terminator and local. An operand lowering made itself (`()`, a junction's flag) has none. tests/tools/owndump prints the span of every statement, operand and terminator, and `keelc own` prints the same. lexdiff's `own` stage compares them, so a wrong span shows up as a wrong span, not only as a diagnostic in the wrong place.

**Moves.** `keelc/src/moves.kl` is moves.cpp function for function: which types are Copy, the move paths, the dataflow to a fixpoint, and then the pass that reports.

- **The state.** moves.cpp keeps it as a map from path to where the path moved. When more than one moved path overlaps a use, it reports the first in the map's order. moves.kl keeps a vector and reports the least in that order: the local first, then each step, a field before a payload, then the variant and the index.
- **Paths.** A path is its place's local and a run of the place's projections, cut at the first Deref or Index, so the state holds no paths of its own. The states on entry to the blocks are runs of one pool.
- **The fixpoint.** Each round that changes something adds a path to some block, and a body has no more distinct paths than it has locals and projections, so the loop has a budget it never reaches.
- **Diagnostics.** They are written as owndump prints the C++ ones, after every body's spans: the message, then the labels, the notes and the help.

**Outcome of moves.** About 900 lines (moves.kl), and spans through hir.kl, lower.kl and kir.kl. `keelc own` agrees with owndump on every repository and fuzz-seed program (2,352), 81 fixed inputs (2 of them for moves) and 2,000 seeded edits; 24 of the programs report 102 move errors between them. Four mutants (a `&mut` argument moved, nothing put back, a write that clears only the owners, the last path in the map's order reported) make the diff fail. A fifth, a scope's start and end keeping its moves, is equivalent: every `let` writes its whole local, which clears them anyway.

**Borrows.** `keelc/src/borrows.kl` is borrows.cpp function for function: the loans, the locals that carry them, the liveness of locals, the conflicts (O0002 to O0004), and the second-class rules (O0005, O0006). The aliasing validator, aliasing.cpp, is not in this part. It reports to the driver, not through diagnostics, and only in assertion builds. It is the next part.

- **Sets.** borrows.cpp keeps ordered sets: of the loans and parameters each local carries, of the live locals, of the live loans. When more than one live loan conflicts with an access, it reports the first. borrows.kl keeps bitsets and reads them in ascending order. A local's origins are bit k for loan k and bit `loans + p` for parameter p, as the C++'s `kParam + p` sorts after every loan.
- **A `&mut` passed on.** The C++ appends a `*` to the place, a projection of its own. The body's projections are a pool that borrows.kl does not change, so an access takes a view: the place, and whether one more `*` follows it.
- **Payload spans.** O0005 points at a payload's type as written. keelc's checker kept only fields' spans, so it now keeps each payload's too, beside it. The prelude's have none, as in C++.
- **Order.** borrows.cpp reports the declarations' O0005 in the order of `hir::Module::adts`, an `unordered_map`: the order of its hash table, not of the source. `keel check` never shows that order, because it sorts what it renders (`CollectingSink::sorted()`): by primary span, then code, message, labels, notes and help, each once. So owndump prints the move and borrow diagnostics sorted as well. `keelc own` records each diagnostic's primary span and where its text starts, and sorts them with the check stage's stable sort: by module, lo and hi, then by text, which is in the same order as those fields.
