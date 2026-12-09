---
title: keel-doc(1)
section: manual
man: "1"
summary: Generate HTML API documentation.
---

# keel-doc(1)

## NAME

keel-doc: generate HTML API documentation

**Available:** W6 (KEEL-101)

## SYNOPSIS

```sh
keel doc [--private] [--open] [-o dir] [file.kl | package-dir]
keel doc --std [--private] [--open] [-o dir]
```

## DESCRIPTION

Builds HTML pages from each module's declarations, their contracts and their `///` comments. Contracts are shown with the signature they belong to, because they are the most precise documentation a function has.

Given a `.kl` file, it documents that file. Otherwise it documents the package (keel.toml(5) FINDING THE PACKAGE): each module of it, the root first. With `--std`, it documents the standard library, one page per module.

`keel doc` reads the source as written. A syntax error is reported, and nothing is written (exit 1). It does not type-check, prove or build, so it documents code that does not prove yet.

### What is documented

The public items of each module, in the order they are written:

- **Functions:** `fn`, `spec fn`, `lemma`, `extern fn`.
- **Types:** structs, with their public fields and their invariant; enums; type aliases, with their `where`.
- **Constants:** `const`.
- **Traits:** with their methods and laws.
- **Laws.**
- **Methods** of an `impl Type`, each named as it is called (`Vec.new`, `Vec.push`), and each `impl Trait for Type`.

A struct with private fields says so after its public ones. With `--private`, every item and field is documented, and each one that is not public is marked **private**.

### An entry

Each item has an entry:

1. **The declaration,** laid out as keel-fmt(1) lays it out: the signature with each contract on its own line, and no body. Two kinds keep their body, because it is their meaning: a `spec fn`, which its users' contracts are stated in, and a law's rule. A lemma's `by` proof is left out.
2. **Marks:**
   - `trusted`;
   - `extern "C"`;
   - `compiler-written`, for a trusted function of std with no body, or a trusted struct, whose C keel writes (keel-audit(1));
   - the source file and line.

   Nothing from proving is shown: `keel doc` does not prove.
3. **The `///` comment above it,** read as a small part of Markdown:
   - a blank `///` line between paragraphs;
   - `code` in backticks, *emphasis* in stars, **strong** in two;
   - lists of lines that start with `- `;
   - [links](https://example.org) written `[text](url)`;
   - code blocks in three backticks.

   Anything else is shown as the text it is.

<!-- test: check W3 -->
```keel
/// A counter that never passes its limit.
///
/// Use `tick` to count:
/// - it stops at `limit`;
/// - it never overflows.
pub struct Counter {
    pub count: u32
    limit: u32
} invariant count <= limit

/// One more, unless it is at its limit.
pub fn tick(c: Counter) -> Counter
    ensures result.count == (if c.count < c.limit { c.count + 1 } else { c.count })
= if c.count < c.limit { Counter { count: c.count + 1, limit: c.limit } } else { c }

fn main() {
    let c = tick(Counter { count: 0, limit: 2 })
    assert(c.count == 1)
}
```

Its page has two entries. `Counter`'s shows the struct with `count` and its invariant, then "and private fields", its file and line, and the comment as a sentence, a paragraph and a list of two. `tick`'s shows its signature and its `ensures`, with no body. `main` is not public, so it appears only with `--private`.

### The pages

The output directory holds:

- `index.html`: every module documented, each with the first sentence of its first item's comment, and how many items it has;
- one page per module, named after it (`std.vec.html`, and `main.html` for a package's root, or the file's name for a file), with a list of its items at the side;
- `style.css`, the docs site's own (`tools/site/style.css`), so the pages look like the manual and need nothing else.

Entries have anchors, so `std.vec.html#Vec.push` names one.

The docs site publishes `keel doc --std` at `api/std/`.

## OPTIONS

| Option | Meaning |
|---|---|
| `-o <dir>` | Write the pages into `<dir>`. Default: the package's `.keel/doc`, or for a file or `--std`, `.keel/doc` in the current directory |
| `--private` | Document every item and field, marking the ones that are not public |
| `--std` | Document the standard library instead of a file or package |
| `--open` | Open `index.html` in a browser when it is written (`xdg-open`, or `open` on macOS); if that fails, print its path. Not with `--diag=sarif`, whose log is all of stdout |

## EXAMPLES

```sh
keel doc --open
keel doc --private -o build/doc
keel doc --std -o site/api/std
```

## EXIT STATUS

`0` success · `1` errors in the source · `2` bad invocation or project (`D0003` for no keel.toml), or the directory cannot be written · `3` internal compiler error.

## SEE ALSO

[keel-fmt(1)](keel-fmt.1.md), [keel-audit(1)](keel-audit.1.md), [keel-style(7)](keel-style.7.md)
