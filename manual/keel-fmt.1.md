---
title: keel-fmt(1)
section: manual
man: "1"
summary: Format Keel source canonically.
---

# keel-fmt(1)

## NAME

keel-fmt: format Keel source canonically

**Available:** W6 (KEEL-100). Rules 1 to 15 date from KEEL-014.

## SYNOPSIS

```sh
keel fmt [--check] [paths...]
```

## DESCRIPTION

Rewrites files in the one canonical style. There are no style options. Each path is a `.kl` file or a directory, searched for `.kl` files at any depth. With no paths, it formats the package: every `.kl` file under the directory holding `keel.toml`, found from the current directory upwards (`D0003` if there is none).

A file with errors in it is left as it is: its diagnostics are printed and the exit status is 1. The other files are still formatted. With `--diag=sarif`, the diagnostics of every file are one SARIF log (keel-diagnostics(5)); `--check`, which prints file names, cannot be combined with it.

Before it writes a file, `keel fmt` parses what it made and checks it holds the same program and the same comments as the original. If not, that is a bug in keel fmt: it writes nothing and exits 3.

## LAYOUT

The one style, decided by the formatter and not by you:

1. Four spaces per level, no tabs, LF line endings, one newline at the end of the file.
2. One blank line between items. Consecutive `use` lines are not separated.
3. A `///` doc comment sits directly above its item.
4. The signature is one line. Each contract is on its own line, indented four spaces. With contracts, the body starts on its own line at column 0 (`= expr`, or `{`); without them, it stays on the signature line.
5. A `while` or `for` with `invariant` or `decreases` puts each clause on its own line, indented one level more than the loop, and opens the block on its own line, the same shape as rule 4. Without clauses, the block opens on the loop's line.
6. A block puts one statement per line, indented one level. An empty block is `{}`. `} else {` and `} else if` stay on the closing brace's line.
7. An `if` branch, a block expression, or the body of a loop without clauses, holding just one value or one statement that fits on a line, stays on one line: `if x < 0 { -x } else { x }`, `if a[i] > best { best = a[i] }`, `for i in 0..n { total += a[i] }`. A function body always opens a new line.
8. One space around binary operators, `=`, `->` and after `:` and `,`, except the ranges `..` and `..=`, which touch their operands: `0..n`, `1..=a.len`. None inside `()` or `[]`, and no trailing commas.
9. Prefix operators touch their operand (`-x`, `&mut x`), with a space between two of them (`- -x`, `& &x`).
10. Parentheses you wrote are kept. The formatter adds them only where the grouping needs them, and around an `if`, a block or a quantifier used as an operand or a condition, so its extent is never in doubt (a quantifier's body reaches as far as it can).
11. `;` appears only where it changes meaning: after a block's last expression when its value is discarded.
12. A struct puts one field per line, and its `invariant` on the closing brace's line: `} invariant lo <= hi`. An enum's variants, and a struct literal's fields, go on one line: `enum State { Open, Closed, Locked }`, `Ring { head: 0, len: 0 }`.
13. A `match` puts one arm per line: `pattern => value`, with `if guard` before the arrow. Nothing is aligned in columns, here or anywhere: alignment turns a one-line change into a many-line diff.
14. Items inside an `impl` follow rule 2: one blank line between them.
15. A law keeps its rule on its own line: `law name(params): rule`. A proof block starts the next line with `by`, in the law's column. A lemma is laid out like a function (rule 4). `ghost let` and `reveal f with fuel 2` are statements like any other.

<!-- test: check W1 -->
```keel
use std.io

/// Adds two numbers whose sum fits.
fn add(a: u64, b: u64) -> u64
    requires a + b <= u64.MAX
= a + b

fn main() {
    let sum = add(40, 2)
    io.println_u64(sum)
}
```

16. **Comments.** A `//` comment on its own line goes above the item, statement, struct field, enum variant, `match` arm, contract or `impl` member that follows it, at that one's indentation. One at the end of a line stays at the end of that construct's last line, one space after it. Comments before a closing `}` stay inside it, after the last line. A comment anywhere else, such as inside an expression, an argument list or a signature, is `F0001`, and the file is not formatted. So a comment is never moved to somewhere else, or lost. An enum whose variants carry comments puts one variant per line.
17. **Blank lines.** Inside a block, a struct, an enum, an `impl`, a trait or a `match`, one blank line is kept wherever you left one or more, and none is added. A blank line right after `{` or right before `}` is removed. Between top-level items there is always one (rule 2). A blank line between a comment and what it sits above is kept too, so a file's opening comment stays apart from its first item.
18. **Lines of up to 100 columns.** A line that would be longer is broken:
    - **The outermost list** on the line that does not fit, an argument list, a parameter list, an array literal or a struct literal, puts one element per line, indented one level more. Its closing bracket goes on its own line at the line's indentation, and there is no trailing comma.
    - **A chain of `&&`, `||`, `==>` or `<==>`** at the top of the line breaks after each of them, its continuation lines indented one level more. The operator ends the line, as keel-lexical(7) NEWLINES needs: a line that starts with an operator could start a new statement.
    - **Each line made** is broken again the same way if it is still too long.
    - A line with nothing to break, such as a long string or name, stays as it is. Columns count characters, and an end-of-line comment and a `///` comment do not count.

<!-- test: check W3 -->
```keel
// Ring buffer helpers.

/// Number of slots.
const SLOTS: usize = 8

struct Ring {
    head: usize // the next slot to read
    len: usize

    // never more than SLOTS
    cap: usize
} invariant len <= cap && cap <= SLOTS && head < SLOTS

fn advance(head: usize, steps: usize) -> usize
    requires head < SLOTS
    requires steps < SLOTS
    ensures result == (head + steps) % SLOTS
= (head + steps) % SLOTS

fn in_window(
    head: usize,
    len: usize,
    slot: usize,
    first_reserved: usize,
    last_reserved: usize
) -> bool
    requires head < SLOTS && len <= SLOTS && slot < SLOTS
= slot != first_reserved &&
    slot != last_reserved &&
    (slot + SLOTS - head) % SLOTS < len &&
    len <= SLOTS

fn main() {
    // start at slot 0
    let r = Ring { head: 0, len: 0, cap: SLOTS }

    let h = advance(r.head, 3) // three on
    assert(h == 3)
}
```

Written with `in_window`'s parameters on its signature line and its body on one line, both over 100 columns, it is laid out as above: the parameter list one per line (the outermost list), and the body after each `&&`.

## OPTIONS

| Option | Meaning |
|---|---|
| `--check` | Do not write. Print the path of each file that would change, and exit 1 if there is one. For CI. |

## EXAMPLES

```sh
keel fmt
keel fmt --check src/
keel fmt std/num.kl
```

## EXIT STATUS

`0` success, or with `--check` nothing to change · `1` errors in the source (`F0001` included), or with `--check` a file to change · `2` bad invocation or project · `3` internal compiler error, including a formatting that would change the program or lose a comment.

## SEE ALSO

[keel-style(7)](keel-style.7.md)
