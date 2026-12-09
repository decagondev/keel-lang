---
title: keel-check(1)
section: manual
man: "1"
summary: Run the front end without proving.
---

# keel-check(1)

## NAME

keel-check: run the front end without proving

**Available:** W1, packages (`keel.toml`) from W2. Ownership checking (`O` codes) comes with W4 and modules spanning several files with KEEL-025; until then a package is its one file, `src/main.kl` or `src/lib.kl`.

## SYNOPSIS

```sh
keel check [options] [path]
```

## DESCRIPTION

Lexes, parses, resolves names, type-checks and ownership-checks. Fast enough to run on every save. Reports `L P N T O` diagnostics. It does **not** prove anything. Use keel-prove(1) for that.

Each stage runs even when an earlier one reported errors, so one run shows every mistake it can; a stage never reports inside code an earlier stage could not make sense of (keel-errors(7)). A program with no errors is also lowered to HIR, and the HIR is checked by an independent validator. A validator failure is a compiler bug: `keel check` prints `internal compiler error` and exits `3`.

`path` is a `.kl` file, checked alone, or a package directory. With no `path`, `keel check` looks for `keel.toml` in the current directory and its parents and checks that package, reporting `D0003` when there is none (keel.toml(5) FINDING THE PACKAGE). A `keel.toml` with a mistake is reported (`D0001`, `D0002`) and the run exits `2` before any source is read.

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=human|json|sarif` | Diagnostic format (default human; json emits one object per line; sarif one SARIF 2.1.0 log). See keel-diagnostics(5) |
| `-q, --quiet` | Only print errors |
| `--color=auto|always|never` | Colour output |
| `--dump-tokens` | Print the token stream, one token per line: `line:col [nl\|end] kind [text]`. `end` marks a newline that ends a statement, `nl` one that does not (keel-lexical(7) NEWLINES). Implies `--stop-after=lex` |
| `--dump-ast` | Print the syntax tree as one S-expression per node line, indented, with source positions. Implies `--stop-after=parse` |
| `--dump-hir` | Print the HIR of a program with no errors (types and modes on every node; the desugarings of keel-types(7) and keel-control(7) done). Nothing is printed when there are errors |
| `--dump-exec` | Print the HIR with ghost and spec code erased: what the C backend compiles (keel-build(1)). Nothing is printed when there are errors |
| `--dump-kir` | Print KIR, the control-flow graph the ownership checker reads (docs/architecture/06-ownership.md section 7): for each compiled function, its locals and its basic blocks of statements, each ending in a jump, a branch, a return or `unreachable`. Ghost and spec code are not in it. Nothing is printed when there are errors. The format is for debugging and may change. W4 |
| `--stop-after=lex\|parse\|resolve\|types` | Run the stages up to this one and report only their diagnostics (debugging, and stage-by-stage tests) |

A dump is text, so a `--dump-*` option cannot be combined with `--diag=json`: that is an invocation error (exit `2`). Only one dump may be given. The dump comes first on stdout, then the diagnostics.

## EXAMPLES

```sh
keel check src/main.kl
keel check --diag=json src/main.kl
keel check --stop-after=parse --diag=json src/main.kl   # syntax errors only
```

## EXIT STATUS

`0` success · `1` errors in the source · `2` bad invocation or project · `3` internal compiler error · `4` C compiler failed on generated code (a Keel bug).

## SEE ALSO

[keel-prove(1)](keel-prove.1.md)
