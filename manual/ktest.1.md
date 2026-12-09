---
title: ktest(1)
section: manual
man: "1"
summary: The repository's regression and smoke test runner, driven by directives in test files.
---

# ktest(1)

## NAME

ktest: run directive-driven regression and smoke tests

**Available:** W0 (KEEL-005). This is an internal tool of the Keel repository, not part of the shipped toolchain. Users run keel-test(1).

## SYNOPSIS

```sh
ktest [options] <file-or-directory>...
```

## DESCRIPTION

A test is a text file (`.kl` for Keel source, `.ktest` for anything else) that carries **directives** in comment lines (`//` or `#`). ktest runs the file's commands and compares what happened with what the directives expect.

```keel
// RUN: %{keel} prove %s --diag=json
// EXPECT-CODE: V0003 @ 4:5
// EXPECT-EXIT: 1
fn bad(a: u32, b: u32) -> u32 {
    a + b
}
```

Directories are searched recursively for `.kl` and `.ktest` files. Directories named `fixtures` or `Inputs` are skipped. They hold files that tests use as input, such as ktest's own deliberately failing fixtures. Every file found **must** contain at least one `RUN` directive: a test that forgot its directives is an error, not a silent pass.

## DIRECTIVES

| Directive | Meaning |
|---|---|
| `RUN: <command>` | A shell command (`/bin/sh -c`). Several are run in order. Every `RUN` but the last must exit 0. All `EXPECT-*` directives apply to the **last** one. |
| `EXPECT-EXIT: <n>` | Exit status of the last command. Default `0`. A command killed by a signal or by the timeout always fails. |
| `EXPECT-OUT: <text>` | One line of expected stdout. Repeat for more lines. stdout must equal these lines exactly, each ending in a newline. `EXPECT-OUT:` with nothing after it expects an empty line. |
| `EXPECT-OUT-FILE: <path>` | stdout must equal the file byte for byte (a golden file). The path is relative to the test file. |
| `EXPECT-CODE: <code> [@ <line>:<col>]` | stdout is `--diag=json` output (keel-diagnostics(5)). Its diagnostics must match the `EXPECT-CODE` lines one to one: every expected code is present (at that position, if given), and **no other diagnostic is present**. |
| `XFAIL: <reason>` | The test is known to fail. The reason must name a ticket (`KEEL-123`). If the test passes, that is reported as **XPASS**, a failure, so stale XFAILs get removed. |

The text after `KEY:` has one leading space removed. A comment line that *looks* like a directive but has an unknown key (for example `// EXPECT-OUTPUT:`) is an error, so typos cannot silently disable a check.

Unless `EXPECT-OUT` or `EXPECT-OUT-FILE` is given, stdout is not compared. stderr is never compared, but it is shown when a test fails.

## SUBSTITUTIONS

In `RUN` commands:

| Text | Replaced by |
|---|---|
| `%s` | Absolute path of the test file |
| `%S` | Absolute path of the directory containing it |
| `%t` | A fresh, empty temporary directory for this test. It is also the working directory |
| `%{name}` | The value given by `-D name=value`, used literally. An undefined name is an error. Commands run in `%t`, so **paths in `-D` values must be absolute** (`-D x=$PWD/build/...`) |
| `%%` | A literal `%` |

## OPTIONS

| Option | Meaning |
|---|---|
| `-D name=value` | Define `%{name}`. An empty value is an error, because it almost always means an unset build variable |
| `-j <n>` | Run up to *n* tests in parallel (default: number of cores). Results are always printed in path order |
| `--filter <text>` | Only run tests whose path contains *text* |
| `--update` | Rewrite expected stdout from actual stdout: the `EXPECT-OUT` lines in the test file, or the `EXPECT-OUT-FILE` file. Nothing else is changed. **Review the diff before committing** |
| `--timeout <seconds>` | Per-command time limit (default 60) |
| `-q`, `--quiet` | Print only failures and the summary |
| `-v`, `--verbose` | Also print commands and output for passing tests |

## OUTPUT

```text
PASS  tests/regress/diag/json.ktest
FAIL  tests/regress/diag/human.ktest
      stdout differs from golden/human.txt:
      --- expected
      +++ actual
      @@ -2 +2 @@
      - --> src/ring.kl:3:5
      + --> src/ring.kl:7:12
XFAIL tests/regress/parse/chains.kl (KEEL-013: chained comparisons not parsed yet)

ktest: 1 passed, 1 failed, 1 expected failure
```

A command that exits 127 ("command not found") gets a hint about relative paths, because that is almost always the cause.

A mismatch in stdout is shown as a unified diff, made with the system `diff -u`. ktest needs a POSIX `sh` and `diff`, which are present on Linux and macOS.

## EXIT STATUS

`0` every test passed or was an expected failure · `1` at least one FAIL or XPASS · `2` usage error, or a malformed test (no `RUN`, unknown directive, undefined substitution, XFAIL without a ticket).

## CTEST INTEGRATION

Every `.kl` and `.ktest` file under `tests/regress/` is registered as a ctest test labelled `regress`, and under `tests/smoke/` as `smoke`. The build defines the standard substitutions, such as `%{diag_fixture}` and later `%{keel}`.

```sh
ctest --preset dev -L regress
build/dev/tools/ktest/ktest -D diag_fixture=$PWD/build/dev/tests/smoke/keel_diag_fixture tests/regress
```

## SEE ALSO

[keel-test(1)](keel-test.1.md), [keel-diagnostics(5)](keel-diagnostics.5.md)
