---
title: keel-audit(1)
section: manual
man: "1"
summary: List everything that is assumed rather than proven.
---

# keel-audit(1)

## NAME

keel-audit: list everything that is assumed rather than proven

**Available:** W5

## SYNOPSIS

```sh
keel audit [--json] [--max-trusted <percent>] [file.kl | package-dir]
keel audit --std [--json] [--max-trusted <percent>]
```

## DESCRIPTION

`keel audit` checks the program, as keel-check(1) does, then lists every part of it that the prover takes on trust. Reviewers read this list; everything else is machine-checked.

| Kind | What | Lines counted |
|---|---|---|
| `trusted fn` | a `trusted fn` or `trusted spec fn` (keel-trusted(7)) | its signature, contracts and body |
| `trusted block` | a `trusted { ... }` in a verified function | the block |
| `assume` | an `assume P` | the statement |
| `extern fn` | an `extern "C" fn` declaration (keel-trusted(7) EXTERN C) | the declaration |
| `device address` | a call of std.mmio(3)'s `at`: that the address is the device's | the call's line |
| `trusted struct` | a type the compiler represents itself (std's `Vec`, `Box`, `Reg`) | the declaration |

Each entry shows where it is, its kind, the function it is in or names, and its line count. Then comes the ratio: trusted lines out of code lines. A **code line** holds something other than whitespace and comments. A line inside two entries, such as an `assume` in a `trusted fn`, counts once.

### The program and std

The program's own modules come first, with their ratio. Then come the std modules it uses (std(3)), with std's own ratio, so a program's ratio is not hidden by std's size, nor raised by it.

A trusted std function with no body is **compiler-written**: keel writes its C itself, as it does for `Vec`, `Box`, std.mmio's `Reg` and `slice.swap`. Each one is listed, marked `compiler-written`, and its contract's lines count. The C is part of keel and is not counted in any ratio; the report states its size.

`--std` audits all of std, whatever the program uses. std's ratio is below 5%.

## OPTIONS

| Option | Meaning |
|---|---|
| `--json` | Print the report as JSON, described below |
| `--max-trusted <p>` | After the report, exit 1 if the program's trusted lines are more than `p` percent of its code lines (std's, with `--std`). `p` is a number from 0 to 100, decimals allowed |
| `--std` | Audit all of std rather than a program |

Without a file or directory, `keel audit` audits the package around the current directory (keel-modules(7)).

## OUTPUT

For examples/kernel/hello (keel-examples(7) TUTORIAL):

```text
src/main.kl:14  trusted fn  outb  3 lines
src/main.kl:19  trusted fn  inb  5 lines

hello-kernel: 8 of 74 code lines trusted (10.8%)
std (std.core, std.option, std.result): 0 of 178 code lines trusted (0.0%)
```

Each entry is `file:line  kind  name  lines`, with `compiler-written` after it when it is. A std module with compiler-written functions adds a last line with the size of their C.

With `--json`, one object on one line, shown wrapped here:

```json
{"program": {"name": "hello-kernel",
             "items": [{"kind": "trusted fn", "name": "outb", "file": "src/main.kl", "line": 14,
                        "lines": 3, "compiler_written": false}, ...],
             "trusted_lines": 8, "code_lines": 74, "percent": 10.8},
 "std": {"modules": ["std.core", "std.option", "std.result"], "items": [],
         "trusted_lines": 0, "code_lines": 178, "percent": 0.0},
 "compiler_c_lines": 221}
```

`percent` is rounded to one decimal; `--max-trusted` compares the exact ratio. With `--std`, `program` is absent.

## EXAMPLES

```sh
keel audit                          # the package here
keel audit --max-trusted 5          # and fail CI above 5%
keel audit --std --json
```

## EXIT STATUS

`0` success · `1` errors in the source, or trusted lines above `--max-trusted` · `2` bad invocation or project · `3` internal compiler error.

## SEE ALSO

[keel-trusted(7)](keel-trusted.7.md), [std.mmio(3)](std.mmio.3.md), [keel-check(1)](keel-check.1.md), [std(3)](std.3.md)
