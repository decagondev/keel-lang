---
title: keel-lsp(1)
section: manual
man: "1"
summary: Run the language server.
---

# keel-lsp(1)

## NAME

keel-lsp: run the language server

**Available:** W6 (KEEL-102)

## SYNOPSIS

```sh
keel lsp
```

## DESCRIPTION

Speaks the Language Server Protocol (version 3.17) over standard input and output, so an editor can show what `keel check` and `keel prove` would say while you type. It provides:

- front-end diagnostics on every edit;
- background proving, with each function's status shown above it (`proven in 12 ms`, `failed: V0006`);
- hover with the type, the declaration and its contracts;
- go to definition;
- formatting, as keel-fmt(1) formats;
- rename, checked so that it cannot change what any name refers to.

`keel lsp` takes no arguments. It reads requests until the editor sends `exit`. It writes nothing but protocol messages to standard output, and nothing to standard error unless something goes wrong.

### What it compiles

Each file the editor opens belongs to a **project**:

- **A package,** when there is a keel.toml in the file's directory or above it, and the file is under that package's `src/` (keel.toml(5) FINDING THE PACKAGE). The project is the whole package: its root module and every other module, as `keel check` compiles them.
- **The file alone,** otherwise, as `keel check file.kl` compiles it.

A file the editor has open is compiled from the editor's text, saved or not. The project's other files are read from disk. The std modules it uses join it, as they join every program.

A keel.toml with a mistake makes its package's files unusable: each open file of it gets that `D` diagnostic, at its first line, until the keel.toml is fixed and the file is edited again.

### Diagnostics

On every change, `keel lsp` runs the front end (lexing to ownership, as keel-check(1) does) on the project, and publishes the diagnostics of each of its files. A file whose diagnostics are gone gets an empty list, so the editor clears them.

Each diagnostic has its code (`T0001`), and its severity: an error, a warning or a note. The message is the diagnostic's message, then each note, its help and its counterexample (keel-errors(7)), one per line. Each label is related information, at its place.

Diagnostics in std's modules are not published, because they are no file of yours.

### Proving

When the front end finds no errors, and 150 ms pass with no further change, a worker proves the project as `keel prove` does: with keel.toml's `proof.timeout_ms` and `proof.jobs` (keel.toml(5)), and the proof cache.

- **An edit cancels it.** The worker stops before its next obligation, and starts again on the new text after the next pause. A run that was cancelled publishes nothing.
- **Results join the diagnostics.** Each obligation not proven is a `V` diagnostic, published with the front end's.
- **std is not proven again on every edit.** Its own functions depend only on this keel, so `keel prove` proves them and the editor does not. Instances of std's generic functions at the project's types, such as `StrBuf.push_str` with its allocator, are proven like the project's own functions.
- **The cache is shared with keel prove.** A package's is its `.keel/cache/proofs`, so what `keel prove` proved is not proven again, and the other way round. A lone file's is kept in memory while `keel lsp` runs.

Each function and lemma of an open file has a code lens on its first line, which says how proving it went:

| Lens | Meaning |
|---|---|
| `proving…` | Not proven yet for this text: the worker is waiting for a pause, or busy |
| `proven in 12 ms` | Every obligation proven; the time is the solver's, summed |
| `proven (cached)` | Every obligation proven, all of them by the cache |
| `proven: nothing to prove` | It has no obligations |
| `failed: V0006` | An obligation not proven: the first one's code, and `(+2)` when there are more |
| `trusted: not proven` | A `trusted fn` or `extern fn` (keel-trusted(7)) |
| `not proven: fix the errors first` | The project has front-end errors, so nothing is proven |

A generic function's lens counts every instance of it together. One that no code uses has no instance to prove (keel-generics(7)), so it has nothing to prove.

When a run ends, or at once when the front end finds errors, `keel lsp` asks the editor to refresh its code lenses (`workspace/codeLens/refresh`), when the editor supports that. It also sends a notification of its own, `keel/proofStatus`, for each open file of the project:

```json
{"uri": "file:///p/src/main.kl", "version": 7,
 "functions": [{"name": "max", "line": 3, "status": "proven", "ms": 12, "codes": []}]}
```

`version` is the editor's version of the text that was proven; `line` counts from 0, as the protocol's lines do; `status` is `proven`, `cached`, `empty`, `failed`, `trusted` or `blocked`, the rows of the table above, and `codes` the failed obligations' codes. A method is named by its type, `Ring.push`. Editors can ignore it; tests and agents read it.

### Hover

Over a name, `keel lsp` shows what it names:

- **An item, a constant or a method:** its declaration as keel-doc(1) shows it, laid out by keel fmt, with its contracts and without its body, then its `///` comment.
- **A variant:** its enum and its payload, `State.Closed(u32)`.
- **A local, parameter or field:** its name and type, `count: u32`.
- **Anything else,** a built-in or a type parameter: what it is, `builtin type u32`.

### Go to definition

From a name, to the name in its declaration: the item, the parameter, the `let`. Std's items and built-ins have no definition to go to.

### Formatting

Formatting a document gives keel-fmt(1)'s layout, as one edit of the whole text. A file with a syntax error, or with a comment keel fmt has no place for (`F0001`), is not formatted: the request fails with a message that says why, and the text is left as it is.

### Rename

Renaming a name renames its declaration and every use of it in the project, `use` lists included: the functions, types, fields, variants, constants, type parameters, parameters and locals of your files. Std's names, built-ins, `self` and the name a `use` brings in cannot be renamed; rename that where it is declared.

The new name must be a name (keel-lexical(7)), and not a keyword. Before answering, `keel lsp` compiles the project as renamed and compares. The rename is refused, with a message, when:

- the renamed project has an error the project did not have, such as a name defined twice;
- or any name in it refers to something else than before, such as a use now caught by another declaration of the new name.

So a rename that `keel lsp` makes changes no program's meaning.

Renaming a field that a struct pattern names (`Pair { left, right }`) is refused for now, because the pattern is not renamed with it.

### Positions

Lines and characters count as the protocol says: lines from 0, and characters in UTF-16 code units. An editor that offers `utf-8` in `general.positionEncodings` gets UTF-8 bytes instead.

### Editor setup

Point your editor's LSP client at `keel lsp`, for files matching `*.kl`, with the language id `keel`.

For VS Code, `tools/editors/vscode` in the Keel repository is a small extension that does this, with a setting, **keel.path**, for where keel is. Its README says how to install it.

## EXAMPLES

<!-- test: check W3 -->
```keel
/// The larger of two.
fn max(a: u32, b: u32) -> u32
    ensures result >= a && result >= b && (result == a || result == b)
= if a > b { a } else { b }

fn main() {
    let m = max(3, 4)
    assert(m == 4)
}
```

Opened in an editor, this shows `proven in 3 ms` (or another time) above `max` and above `main`. Hovering over `max` in `main` shows its signature with its `ensures`, then "The larger of two." Hovering over `m` shows `m: u32`. Renaming `a` to `b` is refused, because `max` already has a parameter `b`.

## EXIT STATUS

`0` after `shutdown` and then `exit` · `1` after `exit` without `shutdown`, or when standard input ends first · `2` bad invocation, such as an argument · `3` internal compiler error.

## SEE ALSO

[keel-check(1)](keel-check.1.md), [keel-prove(1)](keel-prove.1.md), [keel-fmt(1)](keel-fmt.1.md), [keel-doc(1)](keel-doc.1.md)
