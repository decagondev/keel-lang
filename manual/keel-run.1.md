---
title: keel-run(1)
section: manual
man: "1"
summary: Build and run a program.
---

# keel-run(1)

## NAME

keel-run: build and run a program

**Available:** W1

## SYNOPSIS

```sh
keel run [options] [path] [-- args...]
```

## DESCRIPTION

Equivalent to keel-build(1) followed by executing the binary with the given arguments. Exits with the program's exit code.

In W1, `keel run <file.kl> [args...]` builds the file as keel-build(1) does, then runs it with the arguments after the file (put them after `--` when one starts with `-`). From W2, `keel run` with no path, or with a package directory, builds and runs the package (keel.toml(5) FINDING THE PACKAGE); its program's arguments go after `--`: `keel run -- input.txt`. The program's standard output becomes `keel`'s, and its standard error and input are its own. If the build fails, nothing runs and `keel` exits as keel-build(1) would. A program killed by a signal exits `128` plus the signal's number, as a shell reports it.

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=human|json` | Diagnostic format (default human; json emits one object per line). `sarif` is refused: the program prints on stdout too (keel-diagnostics(5)) |
| `-q, --quiet` | Only print errors |
| `--color=auto|always|never` | Colour output |
| `--release` | Optimized build |
| `--paranoid` | Run-time checks for what was proven, as for keel-build(1) PARANOID |
| `--timeout <ms>`, `--fail-fast` | As for keel-prove(1) |

## EXAMPLES

```sh
keel run examples/hello.kl
keel run examples/add.kl
keel run tool.kl -- --verbose input.txt
```

## EXIT STATUS

The program's exit status, or keel-build(1)'s on failure.

## SEE ALSO

[keel-build(1)](keel-build.1.md)
