---
title: keel-explain(1)
section: manual
man: "1"
summary: Explain a diagnostic code.
---

# keel-explain(1)

## NAME

keel-explain: explain a diagnostic code

**Available:** W2 (KEEL-103)

## SYNOPSIS

```sh
keel explain <CODE>
```

## DESCRIPTION

Prints the keel-errors(7) entry for a code, such as `V0003`: its title, what it means, how to fix it, and any example the entry has. The text is the manual's own, carried inside `keel`, so it is always the entry for the version you run. It needs no network and no install path.

The output is plain text: markdown emphasis and link targets are removed, and an example is indented by four spaces. Codes are a letter and four digits, as in diagnostics. Case does not matter: `v0003` is `V0003`. An unknown code gets the closest one as a suggestion when exactly one is closest: `V00003` suggests `V0003`, but `V003` suggests nothing, being as close to `V0013`.

## OPTIONS

| Option | Meaning |
|---|---|
| `--diag=json` | Print `{"code", "title", "text"}` on one line instead, for tools and agents. `text` is the entry's plain text. `--diag=sarif` is refused: an entry is no diagnostic |

## EXAMPLES

```sh
keel explain V0006
keel explain --diag=json T0001
```

Output of `keel explain V0003`:

```text
V0003: arithmetic overflow possible

Meaning: A machine operation may exceed its type's range.

Fix: Add a precondition or invariant bounding the values, use a wider type, or use `+%` if wrapping is intended.
```

## EXIT STATUS

`0` if the code exists. `2` for an unknown code, a missing code, or anything else after it.

## SEE ALSO

[keel-errors(7)](keel-errors.7.md)
