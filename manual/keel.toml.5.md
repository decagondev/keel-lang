---
title: keel.toml(5)
section: manual
man: "5"
summary: The package manifest format.
---

# keel.toml(5)

## NAME

keel.toml: the package manifest format

**Available:** W2. Freestanding targets since W5 (KEEL-084), cvc5 with W6 (KEEL-043), and dependencies other than `std` wait on the package manager question (Q-04, W6). Until modules span files (KEEL-025), a package is one file: `src/main.kl`, or `src/lib.kl` for a library.

## SYNOPSIS

```sh
keel.toml   (at the package root)
```

## DESCRIPTION

A small TOML file at the root of a package. keel-new(1) writes one. **Unknown keys are errors** (D0002), so a typo cannot silently change a build.

```toml
[package]
name    = "ringbuf"        # required
version = "0.1.0"          # required, semver
keel    = "0.0"            # minimum keel version

[build]
target  = "native"         # native | freestanding-x86_64 | freestanding-riscv64
cc      = "cc"             # C compiler
opt     = 2                # 0..3
linker_script = "link.ld"  # freestanding only
boot    = "boot.S"         # extra assembly linked first (freestanding)

[proof]
solver     = "z3"          # z3 | cvc5
timeout_ms = 2000
jobs       = 0             # 0 = number of cores

[deps]
std = { builtin = true }
```

## FINDING THE PACKAGE

A command given a `.kl` file works on that file alone, and no `keel.toml` is read. Otherwise the command works on a package:

- **With no path**, keel looks for `keel.toml` in the current directory (or the `-C` directory), then in each parent in turn, and uses the first it finds.
- **With a directory**, that directory must hold a `keel.toml`.
- Neither finds one: `D0003`, exit `2`.

The directory holding `keel.toml` is the **package root**. The package's source is `src/main.kl`, else `src/lib.kl`; neither is an error (exit `2`). Builds go to `.keel/build/` under the root, the program is named after `package.name`, and proofs are cached in `.keel/cache/` under the root. So `keel build` gives the same result from any directory inside the package.

## SYNTAX

The subset of TOML 1.0 keel reads. Anything outside it is `D0001`, at the place it starts:

- **Comments** run from `#` to the end of the line.
- **Tables:** `[name]` on a line of its own. Each table may appear once.
- **Keys and values:** `key = value`, one per line. A key is letters, digits, `_` and `-`. A key may appear once per table. Keys before the first table, and dotted keys (`a.b = 1`), are not allowed.
- **Strings:** `"..."` on one line, with the escapes `\"`, `\\`, `\n`, `\t` and `\uXXXX`.
- **Integers:** decimal digits, with an optional leading `-` and `_` between digits.
- **Booleans:** `true`, `false`.
- **Inline tables:** `{ key = value, ... }` on one line (used by `[deps]`). They do not nest.
- **Not read:** arrays, literal strings (`'...'`), multi-line strings, floats, dates, and `[[array tables]]`.

## KEYS

| Key | Type | Default | Meaning |
|---|---|---|---|
| `package.name` | string | required | The package's name: letters, digits, `_` and `-`, starting with a letter. The program is `.keel/build/<name>` |
| `package.version` | string | required | `MAJOR.MINOR.PATCH`, three numbers without leading zeros (a `-pre` suffix is allowed) |
| `package.keel` | string | any | The oldest keel that may build the package, `MAJOR.MINOR`. An older keel stops with `D0001` |
| `build.target` | string | `"native"` | `native` builds a hosted program; `freestanding-x86_64` and `freestanding-riscv64` build code with no operating system (keel-build(1) TARGETS). `--target` overrides it |
| `build.cc` | string | `$CC`, then `cc` | The C compiler, a command with options if needed. It comes before `$CC` |
| `build.opt` | integer | `1`, `2` with `--release` | The C optimization level, `0` to `3`, for every build |
| `build.linker_script` | string | none | A linker script, relative to the package root: the build links an `.elf` with it. Freestanding only: `D0001` with `native` |
| `build.boot` | string | none | An assembly file (`.S`), relative to the package root, linked first into the `.elf`; it needs `linker_script` (`D0001` without one). Freestanding only: `D0001` with `native` |
| `proof.solver` | string | `"z3"` | `z3`, or `cvc5` for a keel built with it (`D0001` from one without: keel-prove(1) CROSS-CHECKING). The cache keeps each solver's proofs apart |
| `proof.timeout_ms` | integer | `2000` | The default per-obligation timeout, at least 1. `--timeout` overrides it |
| `proof.jobs` | integer | `0` | Proof workers; `0` means one per core. `-j` overrides it |
| `deps.<name>` | inline table | none | A dependency. Only `std = { builtin = true }` is read; any other is `D0001` until Q-04 is decided |

A key of the wrong type, or a value outside its range, is `D0001`. Every table is optional except `[package]`.

## DIAGNOSTICS

| Code | When |
|---|---|
| `D0001` | Not the TOML subset above, a missing required key, a value of the wrong type or range, or a feature not available yet |
| `D0002` | A table or key keel does not know, with a did-you-mean when one is close |
| `D0003` | No `keel.toml` here or in any parent |

Each is reported at its place in `keel.toml`, and the command exits `2` (a problem with the project, not the source).

## EXAMPLES

```sh
keel new demo && cd demo && keel run      # prints: hello, demo
```

A misspelt key:

```toml
[build]
optt = 2
```

```text
error[D0002]: unknown key `optt` in [build]
 --> keel.toml:2:1
  |
2 | optt = 2
  | ^^^^
  = help: did you mean `opt`?
```

## SEE ALSO

[keel-new(1)](keel-new.1.md), [keel-build(1)](keel-build.1.md), [keel(1)](keel.1.md)
