---
title: Support and Diagnostics
section: architecture
summary: Foundation types (arenas, symbols, spans, Result) and the diagnostics system every stage reports through.
---

# Support and Diagnostics

## 1. `support/`: the foundation

Everything else depends on these few types, so they are small, stable and heavily tested.

```mermaid
classDiagram
    class Arena {
        +alloc~T~(args) T*
        +reset()
        -blocks: vector~Block~
    }
    class Interner {
        +intern(string_view) Symbol
        +str(Symbol) string_view
    }
    class Symbol {
        +uint32 id
    }
    class FileId {
        +uint32 id
    }
    class Span {
        +FileId file
        +uint32 lo
        +uint32 hi
        +merge(Span) Span
    }
    class SourceMap {
        +add(path, text) FileId
        +text(FileId) string_view
        +line_col(FileId, offset) LineCol
    }
    class Result~T,E~ {
        +ok() bool
        +value() T
        +error() E
    }
    Interner --> Symbol
    SourceMap --> FileId
    Span --> FileId
```

| Type | Decision | Why |
|---|---|---|
| `Arena` | Bump allocator. AST and HIR nodes live until the arena is reset. | No ownership graph to manage, very fast, pointers are stable. |
| `Symbol` | 32-bit interned identifier | Comparing names is comparing integers, and it hashes cheaply. |
| `Span` | `{file, lo, hi}` byte offsets, 12 bytes | Line and column are computed lazily only when printing. |
| `Result<T,E>` | ~60-line in-house type (C++20 has no `std::expected`) | **No exceptions in the compiler core.** Errors are values. |
| IDs | `DefId`, `TypeId`, `ExprId` are typed 32-bit indices | Prevents mixing IDs and allows dense side tables. |

Rules:

- No exceptions, no RTTI (`-fno-exceptions -fno-rtti` for compiler libraries). Node kinds are `enum class` with `switch` visitors, and the compiler warns about missing cases.
- No global mutable state. A `CompilerContext` owns the arenas, interner, source map and options, and is passed explicitly.

### 1.1 API contracts (KEEL-003)

Everything is in `keel/support.h`, namespace `keel`. The "contract" column is what callers may rely on. Each row is a law in §3, or a `KEEL_ASSERT`.

| API | Contract |
|---|---|
| `KEEL_ASSERT(cond, msg)` | Checked when `KEEL_ASSERTIONS=1` (dev and asan presets). On failure it prints `file:line: assertion failed: cond: msg` to stderr and aborts. Compiled out otherwise, so `cond` **must not have side effects**. |
| `KEEL_UNREACHABLE(msg)` | Always aborts (in every build), with the same message format. |
| `Id<Tag>` | 32-bit typed index. Defaults to *invalid* (`valid() == false`). Ordered, hashable and `constexpr`. `Id<A>` and `Id<B>` never convert into each other. |
| `Arena::allocate(size, align)` | `align` must be a power of two. Returns memory aligned to `align` that does not overlap any other live allocation and stays valid until `reset()` or destruction. Running out of memory aborts. |
| `Arena::make<T>(args...)` | Constructs a `T` in the arena. **`T` must be trivially destructible** (a compile-time check), because the arena never runs destructors. IR nodes hold `std::span` and `std::string_view` into the arena, never `std::vector` or `std::string`. |
| `Arena::make_array<T>(n)`, `Arena::copy(std::string_view)` | Value-initialized `std::span<T>` of length `n`. An arena-owned copy of a string. |
| `Interner::intern(s)` → `Symbol` | The same text always gives the same `Symbol` and different text gives a different one. The empty string is a valid symbol. |
| `Interner::str(sym)` | The exact interned bytes (NUL bytes included). The view is stable for the interner's lifetime. |
| `Span{file, lo, hi}` | `lo <= hi`, byte offsets. 12 bytes. `merge` requires the same file and returns the smallest covering span. |
| `SourceMap::add(path, text)` → `FileId` | Takes ownership of the text. `FileId`s are dense, starting at 0. |
| `SourceMap::line_col(file, offset)` | 1-based `{line, col}`. `offset <= text.size()`. Lines split at `\n` only. **Columns count UTF-8 characters**, so any byte that is not a continuation byte `10xxxxxx` starts one. This matches keel-diagnostics(5). The line table is built lazily on first use. It is thread-safe (built once under `std::call_once`). |
| `SourceMap::offset(file, LineCol)` → `std::optional<uint32_t>` | The inverse of `line_col` for offsets on a character boundary. `nullopt` if the position does not exist. |
| `Result<T, E>` | Holds exactly one of a value (`ok()`) or an error. `value()` and `error()` assert that the matching state is present. Built from `T` or from `keel::err(e)`. `Unit` stands in for `void`. `[[nodiscard]]`. |
| `ThreadPool(n).run(tasks, task)` (KEEL-035) | Calls `task(worker, i)` exactly once for every `i < tasks`, then returns. Workers are numbered `0..size()-1`, the calling thread is worker 0, and each takes the next unstarted task. A worker runs one task at a time, so state indexed by `worker` needs no lock. One worker means the calling thread, in order. `ThreadPool(0)` is one worker. `hardware()` is at least 1. Law POOL-001. |

**Why arena types must be trivially destructible:** an arena that ran destructors would need a destructor list, which costs memory and time on every node, and that list would be the only thing standing between a forgotten `std::vector` member and a leak. Making it a compile error is simpler and faster. It is the same rule LLVM's bump allocator and Zig's arenas use.

## 2. `diag/`: diagnostics

```mermaid
classDiagram
    class Diagnostic {
        +Code code
        +Severity severity
        +Span primary
        +string message
        +vector~Label~ labels
        +vector~string~ notes
        +optional~string~ help
        +optional~Counterexample~ cex
    }
    class DiagSink {
        <<interface>>
        +report(Diagnostic)
        +error_count() int
    }
    class CollectingSink
    class IDiagRenderer {
        <<interface>>
        +render(vector~Diagnostic~, SourceMap) string
    }
    class HumanRenderer
    class JsonRenderer
    class SarifRenderer
    DiagSink <|.. CollectingSink
    IDiagRenderer <|.. HumanRenderer
    IDiagRenderer <|.. JsonRenderer
    IDiagRenderer <|.. SarifRenderer
    CollectingSink --> Diagnostic
```

- Stages only see `DiagSink&` (interface segregation). They never format output.
- **One table of codes.** `KEEL_DIAG_CODES(X)` in `keel/diag.h` lists every code with its default severity and title. The `Code` enum, `code_name()`, `code_title()` and `default_severity()` are all generated from it. A smoke test requires the table and keel-errors(7) to list exactly the same codes with the same titles (law DIAG-003), so the manual stays the spec.
- **Building a diagnostic is one expression:**

```cpp
sink.report(Diagnostic(Code::V0003, span, "arithmetic overflow possible")
                .with_label(span, "u32 addition may exceed u32.MAX")
                .with_counterexample("a", "4294967295")
                .with_help("add a precondition"));
```

- `Diagnostic::primary` is a `std::optional<Span>`. `nullopt` means the diagnostic concerns the whole invocation (e.g. D0003).
- `CollectingSink::sorted()` sorts and **deduplicates exact duplicates**. The ordering key is total (location, then code, then every remaining field), so the result is independent of report order (law DIAG-002). Renderers print what they are given and never sort.
- Renderers return a `std::string`, and the driver decides where it goes. `JsonRenderer` produces the header, the diagnostics and the summary line exactly as keel-diagnostics(5) specifies. `HumanRenderer{.color = …}` takes colour as an option, so it never inspects the terminal itself and its output is testable.
- Renderers are chosen by the driver: `--diag=human` (default, coloured on a TTY), `--diag=json` (one JSON object per line), `--diag=sarif` (for code-scanning UIs).
- **SARIF, as built (KEEL-104).** keel-diagnostics(5) SARIF has the rules.
  - **`SarifLog` gathers, `SarifRenderer` is one batch.** A log takes batches, each with its own SourceMap, and writes one document. keel fmt needs that: it formats each file with its own SourceMap, and gives one log for all of them (the driver keeps the log while it formats). `JsonLog` does the same for JSON lines (BUG-0055: keel fmt used to write a header and summary per file).
  - **The renderer knows no file system.** `SarifOptions::locate` turns a SourceMap path into an artifact. The driver's says whether a file is under SRCROOT (relative, `%XX`-encoded), elsewhere (an absolute `file://` URI) or std's (`KEELSTD`, when the path is a std source's and no such file exists). SRCROOT is the package's root, which `find_package` records, or else the working directory.
  - **Rules link to the docs site.** `helpUri` is keel-errors(7) at `KEEL_DOCS_URL` (a CMake cache variable, `https://keel-lang.vortixwave.com/` by default). `errors_anchor` makes each anchor as the site's Python-Markdown toc makes heading ids; `diag_sarif_rules_link_to_manual` checks every code's against the page itself.
  - **Validated against OASIS's own schema,** vendored as `tests/smoke/diag/sarif-schema-2.1.0.json`, on the fixture, on random bytes and in every driver test's outline. Laws SARIF-001 (each result is its diagnostic, with the same regions as the JSON lines) and SARIF-002 (any bytes give one valid document; batches add up) check the mapping.
  - **The driver refuses what would break the one document:** `run`, `test`, and the commands that print reports, and the options that print text on stdout. Each refusal is exit 2 with nothing on stdout.
- Diagnostics are **sorted by (file, offset, code)** before rendering, so output is deterministic even though proofs run in parallel.

### 2.1 Code ranges

| Prefix | Stage | Example |
|---|---|---|
| `L` | Lexer | `L0002` unterminated string |
| `P` | Parser | `P0001` expected expression |
| `N` | Name resolution | `N0001` unknown name |
| `T` | Types | `T0001` type mismatch |
| `O` | Ownership | `O0001` use after move |
| `V` | Verification | `V0003` overflow possible |
| `C` | Codegen / cc | `C0001` C compiler failed |
| `D` | Driver / project | `D0001` keel.toml invalid |
| `W` | Warnings (any stage) | `W0001` unused variable |

Codes are **stable forever**. Retired codes are never reused. Each code has a page in `manual/keel-errors.7.md`, and `keel explain V0003` prints it.

### 2.2 JSON shape

The contract (header line, diagnostic lines, summary line, encoding guarantees) is defined in **keel-diagnostics(5)** and [`manual/keel-diagnostics.schema.json`](../../manual/keel-diagnostics.schema.json). It is versioned with `"schema": 1`. AI agents and CI rely on it, so the tests validate real output against the schema file itself.

## 3. Laws for this layer

Even before Keel can prove anything, these are written as RapidCheck properties with 10,000 cases each (see [Testing Strategy](../04-testing-strategy.md)). The IDs match `living/ASSURANCE_LEDGER.md` and the `LAW(...)` names in `tests/prop/`.

| ID | Law |
|---|---|
| SUP-001 | `str(intern(s)) == s` for all byte strings `s` (including NUL and invalid UTF-8) |
| SUP-002 | `intern(a) == intern(b) <==> a == b` |
| SUP-003 | `offset(line_col(o)) == o` for every character-boundary offset `o` |
| SUP-004 | `line_col` is monotonic: `o1 < o2` implies `line_col(o1) < line_col(o2)` (lexicographically) on character boundaries |
| SUP-005 | Arena allocations are aligned as requested, lie inside their block, and never overlap |
| SUP-006 | `arena.copy(s) == s`, and the copy survives further allocations |
| SUP-007 | `Result` holds exactly one state, and returns what it was built with |
| SUP-008 | `merge(a, b)` contains both `a` and `b` and is the smallest span that does |
| SUP-009 | Interning is stable: re-interning any earlier string returns its original symbol, even after many more strings are added |
| DIAG-001 | JSON output parses back to diagnostics equal to the input (valid UTF-8 inputs) |
| DIAG-002 | `sorted()` output is independent of report order, and duplicates appear once |
| DIAG-003 | The code table and keel-errors(7) list the same codes with the same titles |
| DIAG-004 | For *any* bytes in any field, every JSON output line is valid UTF-8 JSON and validates against the schema |
| DIAG-005 | The summary line's counts equal the number of diagnostics of each severity |

Compile-time guarantees are checked with `static_assert` in the unit tests: `Id<A>` does not convert to `Id<B>`, `sizeof(Span) == 12`, and `Arena::make<std::string>` does not compile. Absence of exceptions and RTTI in `libkeel_support.a` is checked from its symbol table (SUP-010).
