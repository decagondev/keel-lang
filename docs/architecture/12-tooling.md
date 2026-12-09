---
title: Tooling
section: architecture
summary: The formatter, doc generator, language server, audit, and the agent proof loop.
---

# Tooling

## 1. `keel fmt`

- One style with **no options**. It works on the AST and keeps comments and blank lines. `use` lines stay in the order written.
- Contract clauses go on their own lines, indented 4 spaces under the signature.
- Lines are 100 columns wide. Long argument lists break one argument per line.
- Law: `fmt(fmt(x)) == fmt(x)`, and `parse(fmt(x)) ≅ parse(x)`.
- **Built in two steps.** KEEL-014 gives `keel::fmt::print(module, names, source)`: the canonical layout of keel-fmt(1) LAYOUT, one line per expression with the fewest parentheses the grouping needs (from `ast::op_info`), proved by PARSE-001 and round-tripped on every fuzz input that parses. KEEL-100 adds comments, blank lines, line breaking at 100 columns and the command (section 1a).

## 1a. As built: comments, blank lines and line breaking (KEEL-100)

keel-fmt(1) rules 16 to 18 have the rules. Here, how they are kept.

- **Comments are trivia.** The lexer drops them for the parser. `lex::comments(file, src)` lexes again and returns each `//` comment (not `///`, which is a token) with its span and whether it is alone on its line.
- **Containers claim them.** A container is anything with a list of slots: the module and impls and traits (items), blocks (statements and the tail), struct fields, enum variants, match arms, a fn's contracts and a loop's clauses. Printing a container calls `Printer::layout(lo, hi, slots)`. It claims each comment in a gap between the slots: one alone on its line goes above the next slot, or to the closing notes; one at the end of a line goes after the slot that ends on that line, or after the opening brace. A comment inside a slot is left for that slot's own containers. Claiming is a pure function of positions, so the printer's trial layouts (an inline block it may discard) can claim twice without harm. A comment no container claims is in `Formatted::misplaced`, and keel fmt reports each as F0001 and writes nothing.
- **Blank lines** come from the same pass. Each slot and own-line comment knows whether the source had a blank line between it and what precedes it in the container. The first in a container never does, so a blank line after `{` goes.
- **Opening brace positions** are not in the AST for every container. A block's and a match's span ends give them; a struct's or enum's `{` is found in the source after its name (`find_char` skips comments; no header holds a string).
- **Line breaking** is a pass over the printed text, `fmt::wrap`. It looks only at lines over 100 columns, lexes each and works on tokens:
  - The depth of each token counts brackets, and `<` `>` of generics, which the canonical layout writes touching what precedes them while comparisons are spaced.
  - In order, it tries: an item's head break, when the rest then fits; the loosest logical operator at depth 0 (`<==>`, `==>`, `||`, `&&`), broken after each; the longest list at depth 0 (a brace only with a comma at its top), one element per line; and the item's head break with the rest broken in turn.
  - Each piece with less content than its line is broken again, which ends.
  - Breaking after an operator, or inside brackets, is a continuation under keel-lexical(7) NEWLINES, so the pass cannot change where a statement ends.
- **The command** (`keel fmt`, in the driver) never writes a file it is not sure of. It parses its output again and checks four things: the output parses without errors; it is the same tree (`fmt::structure`, PARSE-001's ≅, moved here from the test harness); its comments are the same, in the same order; and it formats to itself. A failure is exit 3, naming the file, with nothing written. `--check` prints the files that would change.
- **The repo is fmt-clean,** checked by the ctest `keel_fmt_repo_is_clean`: std, examples, tests/run, tests/proofs/must_pass and every tested manual example. The regress and must_fail corpora are not, on purpose.
- **The program-mutation tool** (`tools/mutate/keel_mutate.py`) leaves claims alone line by line. A claim now runs on over the lines indented under it, since keel fmt lays a `match` in a contract, and a broken one, across lines.

## 2. `keel doc`

Produces HTML from `///` comments **and contracts**. The contract is the most precise documentation of a function, so it is shown prominently, styled like the manual's std pages.

**As built (KEEL-101).** keel-doc(1) has the rules.

- **Its own library,** `compiler/doc` (`keel_doc`), layered on `fmt`, so it reads nothing past the AST. The driver gives it units (module name, page name, file, parsed module, whether in std) and writes the pages it returns. `keel doc` lexes and parses only, so it documents code that does not prove yet, and it is fast.
- **Declarations are printed by keel fmt's printer,** from copies of the items. A fn's body is set to null; a spec fn keeps it, a lemma does not. A law loses its `by`; a trait's and an impl's members are copied the same way. A struct gets only its shown fields, with a note when some are hidden. The copies live in deques for the length of a render, so their addresses stay put. So an entry looks exactly like formatted source, and a change to the layout reaches the docs for free.
- **Marks are decided by syntax:**
  - `trusted` and `extern` are read from the item;
  - `compiler-written` is keel-audit(1)'s rule, a trusted struct or a trusted fn of std with no body.
  - Nothing is proven, so nothing from proving is shown.
- **The Markdown subset** is a line scanner, `doc::markdown`:
  - paragraphs, `- ` lists with continuation lines, and fenced blocks;
  - an inline pass for code, strong, emphasis and links.
  - A link is made only for a web address, a relative path or an anchor; anything else, `javascript:` included, stays text. Everything is escaped.
- **The pages reuse the site:** `tools/site/style.css` is embedded at configure time, as keel-errors(7) is, and written beside them. The page is the site's shell (header, side list, manual header) without its scripts.
- **On the site:** the site lane needs a keel now (`KEEL`, default the release build). It runs `keel doc --std -o site/api/std` after `tools/site/build.py`, and the site has an API tab. The CI site job builds release first, as the proofs job does. The link checker covers the API pages too.
- **Goldens are outlines.** `tests/regress/doc/outline.py` turns a page's main content into one line per element, with its markup written as Markdown again, so a golden is readable and still pins the HTML. One golden, `page.txt`, keeps a whole page.

## 3. `keel lsp`

```mermaid
sequenceDiagram
    participant E as Editor
    participant L as keel lsp
    participant P as Pipeline (in memory)
    E->>L: didChange(file)
    L->>P: re-run lex..ownership for the module (fast, < 50 ms)
    P-->>L: diagnostics
    L-->>E: publishDiagnostics (front end)
    L->>P: prove changed functions only (cached, background)
    P-->>L: V diagnostics as they finish
    L-->>E: publishDiagnostics (proofs), inlay hints "proven" or "failed"
```

Features in order of priority: diagnostics, go to definition, hover with the type and contract, proof status per function (code lens: `proven in 12 ms`), formatting, and rename.

**As built (KEEL-102).** keel-lsp(1) has the rules.

- **Its own library,** `compiler/lsp` (`keel_lsp`), above the driver in the layer table. The driver cannot name it, so `keel lsp` reaches it through the Toolchain: `Toolchain::lsp`, which main.cpp, the composition root, sets to `keel::lsp::serve`. The `keel` binary links it. A Toolchain without it says so (exit 2).
- **Projects come from the driver.** `driver::find_project` finds a file's package (the nearest keel.toml, when the file is under its `src/`) or leaves it alone. `driver::load_project` loads the modules as keel check does, the editor's texts in place of the disk's, under absolute paths, so a published path is a file and std's (`std/vec.kl`) is not. `module_files` is shared with keel check. keel.toml's proof settings and the cache key's solver id (`cache_solver_id`) are keel prove's.
- **Each change runs the whole front end** on the project, on the main thread: lex to ownership, std included. That is under 10 ms on every example in a release build (keel check, process start included), so nothing incremental was needed yet. Its result serves hover, definition, lens and rename until the next change.
- **One worker thread proves.** A clean front end schedules a job: a snapshot of the open texts, run after a 150 ms pause. The worker compiles its own CompilerContext from the snapshot, so the two threads share no compiler state; one mutex guards the server's state and stdout. A new change sets the running job's cancel flag, which `proof::Options::cancel` checks before each obligation. A result is used only if its generation is still the project's newest.
- **The index of names** (`Analysis::occurrences`) is built from what the passes already record: the resolver's uses and declarations, typing's method calls, `Ring.new`-style targets and struct literal fields, field accesses by the base's type, and the names of `use` lists. Hover, definition and rename all read it.
- **Rename is checked by compiling.** The edits are applied in memory and the front end runs again. A new error, or any name of the project's files bound to another declaration than before (offsets shifted by the edits), refuses it. So a gap in the index can make a rename refused, never wrong. Struct patterns' field names are such a gap for now.
- **Positions** are converted by `LineIndex` (UTF-16 by default, UTF-8 when offered); a malformed UTF-8 sequence counts as single bytes, so no character crosses a line break.
- **Tests drive the binary.** `tests/regress/lsp/client.py` is a scripted client: a script of opens, edits and requests, printed with paths as `<dir>` and times as `N`. `rename_law.py` renames every definition of the examples (law LSP-003). `timing.ktest` holds the 1 s acceptance (10 s under sanitizers).

## 4. `keel audit`

Lists everything that is assumed rather than proven: `trusted fn`, `trusted {}` blocks, `extern` functions, `assume` statements, and trait laws taken from trusted impls. Output is human-readable or `--json`. CI can fail if the trusted ratio goes above a threshold (`--max-trusted 5%`).

## 5. The agent loop

Keel is designed to be driven by AI agents as well as humans.

```mermaid
flowchart TD
    H["Human writes laws and contracts"] --> A["Agent writes or edits code"]
    A --> C["keel prove --diag=json --fail-fast"]
    C -->|"exit 0"| G["commit"]
    C -->|"V-codes + counterexamples"| R["Agent reads JSON: kind, span, cex"]
    R --> A
    C -->|"V0011 unknown"| I["Agent adds an invariant, lemma or assert as a hint"]
    I --> A
```

Supports for this loop:

- Stable JSON schema and exit codes.
- Counterexamples in source terms.
- `keel prove --explain fn_name` prints, for one function, every obligation and its status, plus the assumptions in scope.
- `keel guide` prints a condensed language and proof-writing guide for agents (the same content as `manual/keel-agents.7.md`).
- An `AGENTS.md` template in every `keel new` project tells agents to keep laws in place, prove before committing, and never add `trusted` without a human-reviewed reason.
