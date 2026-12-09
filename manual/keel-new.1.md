---
title: keel-new(1)
section: manual
man: "1"
summary: Create a new Keel package.
---

# keel-new(1)

## NAME

keel-new: create a new Keel package

**Available:** W2. `--target` takes `native` and, since W5 (KEEL-084), the freestanding targets.

## SYNOPSIS

```sh
keel new <name> [--lib] [--target <target>]
```

## DESCRIPTION

Creates the directory `<name>/` (under the current directory, or the `-C` directory) holding a package that builds and proves as it is:

| File | Contents |
|---|---|
| `keel.toml` | `[package]` with `name = "<name>"`, `version = "0.1.0"` and `keel` set to this keel's `MAJOR.MINOR`; `[build]` with the target; `[deps]` with `std`. See keel.toml(5) |
| `src/main.kl` | A program printing `hello, <name>`. With a freestanding target: an exported `kmain` and a `@panic_handler`, which halt, since there is nothing to print to (keel-build(1) TARGETS) |
| `src/lib.kl` | With `--lib`, instead of `src/main.kl`: one small function with a contract, which `keel prove` proves |
| `AGENTS.md` | Rules for AI agents working on the package: keel-agents(7)'s loop and rules, word for word, and a pointer to `keel guide` |
| `.gitignore` | `.keel/`, where builds and the proof cache go |

`<name>` is the package name (keel.toml(5) `package.name`): letters, digits, `_` and `-`, starting with a letter. It is refused when `<name>/` already exists, even empty, so `keel new` never changes a file it did not write. On success `keel new` prints one line naming the directory, which `-q` silences.

## OPTIONS

| Option | Meaning |
|---|---|
| `--lib` | Library package: `src/lib.kl`, no `main` |
| `--target <t>` | Initial `build.target`: `native` (the default), `freestanding-x86_64` or `freestanding-riscv64` |
| `-q, --quiet` | Print nothing on success |

## EXAMPLES

```sh
keel new demo && cd demo && keel run      # prints: hello, demo
keel new ringbuf --lib && keel prove ringbuf
```

## EXIT STATUS

`0` success · `2` bad invocation: no name, an invalid name, `<name>/` already exists, an unknown target, or a file could not be written.

## SEE ALSO

[keel.toml(5)](keel.toml.5.md), [keel-agents(7)](keel-agents.7.md), [keel(1)](keel.1.md)
