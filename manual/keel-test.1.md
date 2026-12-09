---
title: keel-test(1)
section: manual
man: "1"
summary: Prove the package, then run its test blocks.
---

# keel-test(1)

## NAME

keel-test: prove the package, then run its test blocks

**Available:** W3 (ktest directives W0)

## SYNOPSIS

```sh
keel test [options] [file.kl | package-dir] [filter]
```

## DESCRIPTION

Proves everything, then compiles and runs every `test "name" { ... }` block whose name contains `filter`. Inside tests, `expect(cond)` is a run-time check that fails the test.

Tests complement proofs. They are smoke and regression checks for what proofs cannot see, such as I/O and trusted code.

**What is tested.** The file given, or the package (keel.toml(5) FINDING THE PACKAGE) when no file is: the test blocks of every module of the package, not of std. A word that ends in `.kl` or names a directory is the target; the other word, if any, is the filter, matched as a substring of each test's name (case matters). With no filter every test runs.

**Proving.** A test block is proven like a function with no parameters (keel-contracts(7) VERIFICATION): every operation's safety, every call's `requires`. `expect(cond)` is not an obligation: it is what the run checks. After it, the proof assumes `cond`, since a failed `expect` stops its test. An obligation that is not proven stops `keel test` before anything runs, as for keel-build(1).

**Running.** The tests are built into one program, with keel-build(1)'s compiler and options, and run in source order, module by module. A test fails at the first `expect` that is false, or when it panics (a `panic`, an `unreachable()`, or with `--paranoid` a failed check); the rest of that test does not run, and the next test does. What a test prints goes to standard output as it runs. Then one line for the test, on standard output:

```text
ok push then pop returns the same value
FAILED pops in order
```

A failure says why on standard error: `expect failed at <file>:<line>:<col>`, or the panic's own message. The last line counts the tests run (`1 test: ...` for one), and those the filter left out, if any:

```text
2 tests: 1 passed, 1 failed, 3 filtered out
```

`keel build` and `keel run` leave test blocks out; `keel prove` proves them too. `expect` outside a test block is an error (N0001).

The Keel repository's own regression and smoke tests use a separate, directive-driven runner. It is documented in ktest(1).

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=human|json` | Diagnostic format (default human; json emits one object per line). `sarif` is refused: the program prints on stdout too (keel-diagnostics(5)) |
| `-q, --quiet` | Only print errors |
| `--color=auto|always|never` | Colour output |
| `--release` | Optimized build, as for keel-build(1) |
| `--paranoid` | Run tests with run-time checks enabled (keel-build(1) PARANOID) |
| `--timeout <ms>`, `--fail-fast` | As for keel-prove(1) |

## EXAMPLES

```sh
keel test
keel test push
keel test examples/ring.kl
```

## EXIT STATUS

`0` every test passed (or there were none) · `1` errors in the source, or a test failed · `2` bad invocation or project · `3` internal compiler error · `4` C compiler failed on generated code (a Keel bug).

## SEE ALSO

[keel-prove(1)](keel-prove.1.md), [ktest(1)](ktest.1.md)
