---
title: Driver, CLI and Projects
section: architecture
summary: The keel command, keel.toml, the pass pipeline and the composition root.
---

# Driver, CLI and Projects

## 1. One binary, git-style subcommands

| Command | Does | Stops after |
|---|---|---|
| `keel new <name>` | Create a package skeleton | — |
| `keel check` | Lex, parse, resolve, types, ownership | front end |
| `keel prove` | `check` plus all proof obligations | proof |
| `keel build` | `prove` plus erase, emit C and cc | binary |
| `keel run` | `build` and execute | — |
| `keel test` | `prove` plus run `test` blocks | — |
| `keel fmt` | Canonical formatting (`--check` for CI) | parse |
| `keel doc` | HTML API docs from `///` comments and contracts | types |
| `keel audit` | List trusted code, assumptions and extern functions | types |
| `keel explain <CODE>` | Print the manual page for a diagnostic | — |
| `keel lsp` | Language server on stdio | — |

`build` never skips `prove`. **There is no flag to build unproven code** (P1). For fast iteration there is `keel build --paranoid`, which still proves everything and also keeps run-time checks.

## 2. Pipeline

```mermaid
classDiagram
    class Pass {
        <<interface>>
        +name() string_view
        +run(CompilerContext&) PassResult
    }
    class Pipeline {
        +add(unique_ptr~Pass~)
        +run(CompilerContext&, StopAfter) int
    }
    class CompilerContext {
        +Options opts
        +SourceMap sources
        +Interner names
        +DiagSink& diag
        +Crate crate
    }
    Pass <|.. LexParsePass
    Pass <|.. ResolvePass
    Pass <|.. TypeCheckPass
    Pass <|.. OwnershipPass
    Pass <|.. ProvePass
    Pass <|.. ErasePass
    Pass <|.. CodegenPass
    Pass <|.. LinkPass
    Pipeline --> Pass
    Pipeline --> CompilerContext
```

- Each pass is one class with one job (single responsibility). The pipeline runs passes in order and stops at the **error barrier**: a pass that needs a program with no errors does not run once there are errors.
- `--time-passes` prints the time spent in each pass.

**As built (KEEL-051, `keel/driver.h`):**

- **The barrier is a property of the pass.** Front-end passes (lex, parse, resolve, types) recover from earlier errors and never report inside code an earlier pass could not make sense of, so they always run: one `keel check` shows every mistake it can. Lowering, and everything after it, declares `needs_clean_input()` and is stopped by the barrier. This is how keel-check(1)'s "each stage runs even when an earlier one reported errors" and the barrier fit together.
- **Stages.** Each pass belongs to a `Stage` (Lex, Parse, Resolve, Types, Lower; later tickets add their own), and `--stop-after` runs the passes up to that stage.
- **Internal errors.** A pass returns `InternalError` with its findings in `ctx.internal_errors` (the HIR validator's objections, or an input an earlier pass should have left); nothing after it runs, no diagnostics are printed, and `keel` exits 3. A failed `KEEL_ASSERT` goes the same way: `main` installs a handler (`support`'s `set_assertion_handler`) that reports the internal error and exits 3 instead of aborting.
- **The seam.** `driver::run` takes a `Toolchain`, whose `check_pipeline` builds the pipeline. `main.cpp` fills it with the standard passes; tests fill it with fakes (`tests/unit/driver/pipeline_test.cpp`). `make_pass(stage)` gives the standard pass of a stage, so a test can mix real and fake passes.

## 3. Composition root

`driver/main.cpp` is the **only** file that names concrete implementations:

```cpp
auto solver  = make_solver(opts.solver);        // Z3Solver / Cvc5Solver
auto cache   = make_cache(opts.cache_dir);      // DiskCache / MemoryCache
auto backend = make_backend(opts.target);       // CBackend
Pipeline p = standard_pipeline(*solver, *cache, *backend);
return p.run(ctx, stop_after(cmd));
```

Tests build their own pipelines with fakes, such as a `ScriptedSolver` that returns canned verdicts. This is dependency inversion in practice.

**The language server (KEEL-102)** is chosen here too. `keel_lsp` sits above the driver, so the driver cannot call it; `Toolchain::lsp` carries it in, and main.cpp sets it to `keel::lsp::serve`, with `Io::in` its standard input. The driver gives the server what it needs from below: `find_project`, `load_project` and `cache_solver_id` (docs/architecture/12-tooling.md §3).

## 4. `keel.toml`

```toml
[package]
name    = "ringbuf"
version = "0.1.0"
keel    = "0.1"          # minimum language version

[build]
target  = "native"       # native | freestanding-x86_64 | freestanding-riscv64
cc      = "cc"
opt     = 2

[proof]
solver      = "z3"
timeout_ms  = 2000
jobs        = 0          # 0 = number of cores

[deps]
std = { builtin = true }
```

Unknown keys are an error (`D0002`), not a warning. Typos fail loudly (P9).

## 5. Exit codes (stable, for scripts and agents)

| Code | Meaning |
|---|---|
| 0 | success |
| 1 | user errors in the source (any `L P N T O V` code) |
| 2 | bad invocation or project (`D` codes) |
| 3 | internal compiler error (a bug; prints a report link) |
| 4 | the C compiler failed on generated code (`C0001`, a bug) |

## 6. Project discovery

`keel` walks up from the current directory to find `keel.toml`. Sources are `src/**/*.kl`. Tests are `test` blocks anywhere and also `tests/*.kl`. Build output goes to `.keel/build/`, and the cache to `.keel/cache/`. Section 8 says what is built so far.

## 7. As built (KEEL-050)

- **The binary.** `compiler/driver/src/main.cpp` asks the OS what `run` needs to know (is stdout a terminal, is `NO_COLOR` set) and calls `keel::driver::run(args, io)`, which does the rest with the streams it is given. Tests call `run` with string streams, so every exit code and message is tested in-process (`tests/unit/driver`, laws DRV-001 and DRV-002). The binary is `build/<preset>/bin/keel`.
- **The command line.** One hand-written parser. Global options (`--diag`, `--color`, `-q`, `-C`, `--version`, `--help`) may appear before or after the command; anything else after the command is the command's to judge. `--` ends the options. Unknown commands and options get the keel-modules(7) suggestion rule, reusing `resolve::edit_distance`.
- **Two kinds of exit 2.** An invocation problem is one `keel: ...` line on stderr and nothing on stdout, so `--diag=json` output stays well-formed. A project problem (`D` codes) is a diagnostic in the chosen format.
- **The command table** (`commands()`) is keel(1)'s table, with each page's **Available** wave. `keel_cli_matches_manual` compares the binary with the pages, so the two cannot drift.
- **`keel check`** runs the front-end pipeline (section 2): lex, parse, resolve and types, each even after earlier errors, then, for a program with no errors, lowering with the HIR validator. `--stop-after` and the dumps choose where it stops; the dumps and diagnostics are printed from the `CompilerContext` after the pipeline returns.
- **Not yet:** several files (KEEL-025) and `--dump-kir` (the back end). Each is refused with exit 2 and the ticket or wave that brings it. SARIF came with KEEL-104 (docs/architecture/01-support-and-diagnostics.md). Packages came with KEEL-055 (section 8).

## As built: `keel explain` (KEEL-103)

- **The manual inside the binary.** keel-errors(7) is embedded at configure time: `compiler/driver/src/errors_manual.cpp.in` holds `@KEEL_ERRORS_MD@` in a raw string. The manual is a CMAKE_CONFIGURE_DEPENDS, so editing it reconfigures and the binary always carries the entries of its own source.
- **`error_entry(manual, code)`** returns the `### CODE: title` section up to the next heading, as plain text. `**` is removed, a link reads as its text, and an example loses its fences and is indented by four spaces.
- **`keel explain CODE`** looks up the code in any case. An unknown code is exit 2 with the usual did-you-mean (one unique closest code). `--diag=json` prints `{"code", "title", "text"}`.
- **DIAG-003** holds the manual to the code table. A driver test runs `keel explain` on every code in `all_codes()`, so a code with no section, or a section the parser cannot find, fails the build.

## 8. As built: packages (KEEL-055)

- **`manifest.{h,cpp}`** reads keel.toml(5) in two steps.
  - First the TOML subset becomes tables of keys, each key with its value and both their spans. A line that does not parse is reported and skipped, so one run shows every mistake.
  - Then the keys keel defines are checked one by one: types, ranges, features not available yet (D0001), and unknown tables and keys (D0002, with the keel-modules(7) did-you-mean plus a unique-prefix rule: `timeout` names `timeout_ms`).
  - It returns a `Manifest` only when nothing was reported. Laws TOML-001 (total, every report inside the text) and TOML-002 (written values read back) hold it to that.
- **Finding the package** (`find_package`): a path that is not a directory is a file, compiled alone, reading no keel.toml.
  - No path means the nearest keel.toml from the `-C` directory up; a directory path must hold one.
  - The source is `src/main.kl`, else `src/lib.kl`, until KEEL-025 lets a package span files.
  - `keel run -- args` is a package with arguments: `Invocation::dashes_at` records that `--` came before any word.
- **What a package changes** is one `Target`: the `.keel` directory (build and cache under the package root, so any directory inside the package gives the same build), the program's name (`package.name`, also the C module name), and `build.cc` and `build.opt` for `BuildRequest`.
  - `proof.timeout_ms` and `proof.jobs` become the prove defaults unless `--timeout` or `-j` was given (`CheckOptions::timeout_given`, `jobs_given`).
  - Paths in diagnostics and in `built ...` are shown relative to the current directory.
- **`keel new`** validates the name and refuses an existing directory before it writes anything.
  - It writes `new_manifest()`, which TOML-002's reader accepts (NEW-001), a hello `main.kl` or a proved `lib.kl`, an AGENTS.md distilled from keel-agents(7), and a `.gitignore` for `.keel/`.
  - `--target` accepts `native` only until W5.

## 9. As built: modules (KEEL-025)

`run()` adds the root file (`src/main.kl`, else `src/lib.kl`, or the one file given) as the first `CompilerContext::Unit`. For a package, `modules()` then adds every other `.kl` under `src/`, sorted by path. Each is named by its path (`src/net/ipv4.kl` is `net.ipv4`); a path segment that is not a name is a `keel:` error, never a skipped file. The lex and parse passes run per unit. The parse pass then makes the program module, whose items are all the units' (the root's alone for one file). The resolve pass hands the units to `resolve::resolve`, and every later pass sees one program. `--dump-tokens` shows the root's tokens.

## 10. As built: std modules (KEEL-096)

`std/*.kl` is embedded at configure time (`compiler/driver/CMakeLists.txt` writes `std_sources.cpp`; `std/spec.kl` is module `std.spec`, shown as `std/spec.kl`). The parse pass follows each module's `use std.x`: an embedded module not loaded yet is lexed, parsed and added as a unit, so the std modules a program uses (and theirs) join it. std.io stays W1's built-in. A std module with no source is still opaque to the resolver (KEEL-090 writes them).

## 11. As built: the prelude's modules (KEEL-090)

The parse pass always adds `std.option` and `std.result` (`prelude()`), the methods of the compiler-declared Option and Result, so every program has them as it has the types. `--dump-ast` shows the root file only.

## 12. As built: keel audit (KEEL-087)

`keel audit` is a check-like command (`CheckOptions::audit`). It finds the file or package as `keel check` does and runs the same stages. On success, `collect_audit` (`audit.cpp`) walks the context's units:
- **Items:** each trusted fn, `extern` fn and `trusted struct`, impl members included.
- **Statements:** each `assume` and `trusted { }`, through `ast::walk`.
- **Device addresses:** each use of std.mmio's `at` in the program's files, from the resolution's uses.

Lines come from `SourceMap::line_text`. A code line is anything but whitespace and a `//` comment, and each file's trusted lines are a set, so a line in two entries counts once.

Units named `std.*` go to the std part, the rest to the program. A std trusted fn with no body is marked compiler-written. `KEEL_COMPILER_C_LINES`, which CMake counts at configure time from cgen.cpp's `TRUSTED` and `DEVICE` regions, is the size of their C.

`--std` checks a generated root, `<std>`, that uses every std module but the prelude's, and reports only the std part. `--max-trusted` compares the exact ratio, the program's or with `--std` std's, after the report is printed; above it, exit 1. Output is `audit_text` or `audit_json`. Tests are in `tests/regress/audit/`.
