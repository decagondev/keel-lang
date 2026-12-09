---
title: keel(1)
section: manual
man: "1"
summary: The Keel toolchain driver.
---

# keel(1)

## NAME

keel: the Keel toolchain driver

**Available:** W0

## SYNOPSIS

```sh
keel <command> [options] [file|dir]
keel --version
keel --help
keel help [command]
keel <command> --help
```

## DESCRIPTION

`keel` is a single binary with subcommands. Given a `.kl` file, a command works on that file alone. Otherwise it works on a package: it walks up from the current directory to the nearest `keel.toml`, or takes the directory it is given (keel.toml(5) FINDING THE PACKAGE).

| Command | Does |
|---|---|
| `new` | create a package |
| `check` | parse, resolve, type-check, ownership-check |
| `prove` | check + prove every obligation |
| `build` | prove + compile to a binary |
| `run` | build + execute |
| `test` | prove + run `test` blocks |
| `fmt` | format source |
| `doc` | generate API docs |
| `audit` | list trusted code |
| `explain` | print a diagnostic's manual entry |
| `lsp` | language server |
| `guide` | print keel-agents(7) |

**There is no way to build without proving.**

Options may come before or after the command (`keel --diag=json check f.kl` and `keel check --diag=json f.kl` are the same). Each command's page lists the options it adds.

A command that is not built yet says so and names the wave its page promises, then exits `2`: `keel prove: not implemented yet (keel-prove(1), wave W1)`. The **Available** line at the top of each command's page is the authority on when a command arrives.

A command that does not exist exits `2` and names the closest command, by the same rule as names in code (keel-modules(7)): one edit away for words of up to four letters, two for longer ones, and nothing when two commands are equally close:

```text
$ keel chek f.kl
keel: unknown command `chek`; did you mean `check`?
```

With no command, `keel` prints the usage on stderr and exits `2`; `keel --help` and `keel help` print it on stdout and exit `0`.

Invocation errors (an unknown command or option, a file that cannot be read, a missing value) are one line on stderr starting `keel: `. They are not diagnostics, so with `--diag=json` stdout holds only the JSON lines of keel-diagnostics(5).

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=human|json|sarif` | Diagnostic format (default human; json emits one object per line; sarif one SARIF 2.1.0 log, for check, prove, build, fmt and doc). See keel-diagnostics(5) |
| `-q, --quiet` | Only print errors: warnings and notes are left out of human output. JSON output is never filtered |
| `--color=auto|always|never` | Colour output. `auto` (the default) colours only when stdout is a terminal and `NO_COLOR` is unset |
| `--version` | Print `keel <version> (z3 <version>)`, for example `keel 0.0.0 (z3 4.13.4)`, and `, cvc5 <version>` before the `)` when keel is built with cvc5 (keel-prove(1) CROSS-CHECKING). The Z3 version is that of the library `keel` is running with, not the one it was built against |
| `-h, --help` | Print the commands and options. After a command, print that command's usage |
| `-C <dir>` | Run as if started in `<dir>`, which must exist (else exit `2`). Relative paths are taken from `<dir>`, and diagnostics name files as given. Several `-C` combine: `-C a -C b` is `a/b` |
| `--time-passes` | After the command, print on stderr how long each compiler pass took, one line each: `time: <pass> <ms> ms`. Passes that did not run are not listed |

## EXAMPLES

```sh
keel new hello && cd hello && keel run
keel prove --diag=json src/ring.kl
```

## EXIT STATUS

`0` success · `1` errors in the source · `2` bad invocation or project · `3` internal compiler error · `4` C compiler failed on generated code (a Keel bug).

An internal compiler error is a bug in `keel`, never in your program: a check inside the compiler failed. `keel` prints `keel: internal compiler error:` and what failed on stderr, asks you to report it with the input, and exits `3`. Diagnostics found before it are not printed, because the compiler's state can no longer be trusted.

## SEE ALSO

[keel-intro(7)](keel-intro.7.md), [keel-prove(1)](keel-prove.1.md), [keel-build(1)](keel-build.1.md), [keel.toml(5)](keel.toml.5.md)
