---
title: keel-lexical(7)
section: manual
man: "7"
summary: Lexical structure covering characters, comments, identifiers, literals and the newline rule.
---

# keel-lexical(7)

## NAME

keel-lexical: how Keel source text is split into tokens

**Available:** W1

## SOURCE TEXT

Source files are UTF-8 with the extension `.kl`. Invalid UTF-8 is an error anywhere in the file, including strings and comments.

Whitespace is space, tab and newline. A newline is LF or CR LF. A **lone CR is an error**, so a file never contains a line break that some tools see and others do not. Other control characters, including form feed and DEL, are errors outside escapes. A UTF-8 byte order mark at the very start of the file is ignored.

## COMMENTS

```keel
// line comment
/// doc comment, attached to the next item and shown by keel doc
```

A comment runs to the end of the line. `///` followed by anything but `/` starts a doc comment. `////` is an ordinary comment. There are no block comments.

## IDENTIFIERS AND KEYWORDS

`[A-Za-z_][A-Za-z0-9_]*`. By convention types are `PascalCase` and everything else is `snake_case`. Identifiers are ASCII, so `café` is an error and no two names can look the same.

A lone `_` is the wildcard pattern, not an identifier. `_x` is an identifier.

Reserved words:

```text
as asm assert assume break by const continue decreases effects else ensures enum
exists extern false fn for forall fuel ghost if impl in invariant law lemma let
loop match mut never old pub requires result return reveal self spec struct test
trait true trusted type use var where while with
```

## INTEGER LITERALS

```ebnf
int     = ( dec | "0x" hex | "0o" oct | "0b" bin ) [ suffix ] ;
dec     = "0" | nonzero { [ "_" ] digit } ;
hex     = hexdigit { [ "_" ] hexdigit } ;              (* a-f or A-F *)
suffix  = "u8" | "u16" | "u32" | "u64" | "usize"
        | "i8" | "i16" | "i32" | "i64" | "isize" ;
```

<!-- test: check W1 -->
```keel
fn literals() {
    let a = 42
    let b = 0xFF_FF
    let c = 0o755
    let d = 0b1010_0101u8
    let e = 1_000_000usize
}
```

The rules are deliberately strict. Each one removes a way to misread a number:

- **No leading zeros.** `017` is an error, because in C it means 15. Write `17` or `0o17`.
- **Prefixes are lowercase.** `0X1F` is an error.
- **`_` goes between two digits**, never doubled, first, or last: `1__0`, `0x_FF` and `1_u8` are errors.
- **There are no floating-point literals.** `1.5` is three tokens.

An unsuffixed literal takes its type from context (default `i32`) and may be any size; the type checker checks it fits. A suffixed literal must fit its type, or the lexer reports L0004. For signed types the lexer allows one more than the maximum, because `-128i8` is the literal `128i8` negated; `128i8` on its own is rejected by the type checker. `usize` and `isize` are checked as 64-bit here, and against the target's width later.

## OTHER LITERALS

| Kind | Examples | Type |
|---|---|---|
| Boolean | `true`, `false` | `bool` |
| Byte | `b'a'`, `b'\n'`, `b'\xFF'` | `u8` |
| String | `"hi\n"`, `"\u{1F600}"` | `str` |
| Array | `[1, 2, 3]`, `[0; 64]` | see keel-types(7) |

| Escape | Meaning | In strings | In bytes |
|---|---|---|---|
| `\n \r \t \0` | LF, CR, tab, NUL | yes | yes |
| `\\ \" \'` | backslash, quotes | yes | yes |
| `\xHH` | the byte `0xHH` | up to `\x7F` (a `str` is UTF-8) | any |
| `\u{H…}` | Unicode scalar value, 1 to 6 hex digits, not a surrogate | yes | no |

Strings end on the line they start; use `\n` for line breaks. A byte literal holds exactly one byte: one ASCII character or one escape.

<!-- test: check W1 -->
```keel
fn escapes() {
    let greeting = "caf\u{E9} \u{2603}\n"
    let tab = b'\t'
    let max = b'\xFF'
}
```

## OPERATORS AND PUNCTUATION

```text
+  -  *  /  %  +%  -%  *%       arithmetic (+% wraps)
== != <  <= >  >=               comparison (chained, see keel-syntax(7))
&& || !  ==> <==>               logic (==> and <==> in specs)
&  |  ^  << >>                  bits
=  += -= *= /= %= &= |= ^= <<= >>=
-> => .  .. ..= :  ,  ;  @  ?
(  )  [  ]  {  }
```

The lexer always takes the **longest** operator that matches: `<==>` before `<=`, `..=` before `..`, `<<=` before `<<`. So `a<==>b` is `a <==> b`. Precedence is in keel-syntax(7).

## NEWLINES

A newline ends a statement **unless**:

1. the line ends with a binary or assignment operator, `as`, `,`, `(`, `[`, `{`, `->`, `=>`, `:` or `.`; or
2. the newline is inside `( )` or `[ ]` (the innermost open bracket decides, so a `{ }` block inside parentheses still has statements); or
3. the next line starts with a clause keyword (`requires`, `ensures`, `decreases`, `invariant`, `effects`, `where`, `by`), `=`, `.` or `else`.

That is the whole rule, applied the same way by the compiler, `keel fmt` and the language server. A newline that ends a statement also ends the expression in progress. That is why a function body may start on its own line after the contracts: the newline ends the last contract, and the parser expects the body there.

```keel
let total = price +
    tax                                  // rule 1
let m = max(first,
            second)                      // rule 2
fn f(x: u32) -> u32
    requires x > 0                       // rule 3
= x - 1
if ok { a() }
else { b() }                             // rule 3
```

**Put the operator at the end of the line, not the start.** A line that starts with `-`, `*`, `&` or `!` is a new statement, because those are also prefix operators:

```keel
let a = b
    - c          // two statements: `let a = b`, then `-c`
let a = b -
    c            // one statement
```

In comma-separated declaration lists inside braces (struct fields, enum variants, struct literals, match arms), a newline also acts as a separator. Trailing commas are allowed. `;` may separate two statements on one line.

**Items always start fresh.** A line that starts with an item keyword (`fn`, `pub`, `use`, `const`, `spec`, `struct`, `enum`, `type`, `trait`, `impl`, `law`, `lemma`, `extern`, `test`) closes any brackets still open before it and ends the statement before it, even when the line before ends with an operator. A correct program never has such a line inside `( )` or `[ ]`, or continuing an expression, so this changes nothing for it; for a program with an unclosed `(`, it keeps the mistake from swallowing the rest of the file, and after `x: Option<u8>`, whose `>` looks like an operator, the next item still starts fresh.

The same holds between the elements of a list in braces (struct fields, struct literal fields, enum variants, match arms): a line break separates them even after a closing `>`.

`keel check --dump-tokens` shows the rule's decision: `end` marks a newline that ends a statement, and `nl` one that does not.

## OPERATORS AND PUNCTUATION

```text
+  -  *  /  %  +%  -%  *%       arithmetic (+% wraps)
== != <  <= >  >=               comparison (chained, see keel-syntax(7))
&& || !  ==> <==>               logic (==> and <==> in specs)
&  |  ^  << >>                  bits
=  += -= *= /= %= &= |= ^= <<= >>=
-> => .  .. ..= :  ,  ;  @  ?
(  )  [  ]  {  }
```

The lexer always takes the **longest** operator that matches: `<==>` before `<=`, `..=` before `..`, `<<=` before `<<`. So `a<==>b` is `a <==> b`. Precedence is in keel-syntax(7).

## NEWLINES

A newline ends a statement **unless**:

1. the line ends with a binary operator, `,`, `(`, `[`, `{`, `->`, `=>`, `=`, `:` or `.`; or
2. the newline is inside `( )` or `[ ]`; or
3. the next line starts with `requires`, `ensures`, `invariant`, `decreases`, `.` or `else`.

In comma-separated declaration lists inside braces (struct fields, enum variants, struct literals, match arms), a newline also acts as a separator. Trailing commas are allowed. `;` may separate two statements on one line.

```keel
let total = price +
    tax                                  // rule 1
let m = max(first,
            second)                      // rule 2
fn f(x: u32) -> u32
    requires x > 0                       // rule 3
= x - 1
if ok { a() }
else { b() }                             // rule 3
```

## OPERATORS

See [keel-syntax(7)](keel-syntax.7.md) for precedence.

## DIAGNOSTICS

The lexer reports every error in the file and keeps going, so the parser still sees a complete token stream:

| Code | For | Recovery |
|---|---|---|
| `L0001` | A character that cannot start a token, invalid UTF-8, a control character, a malformed number (`017`, `0b102`, `1__0`, `5u7`) | A run of bad characters becomes one error token |
| `L0002` | A string or byte literal with no closing quote on its line | The literal ends at the end of the line |
| `L0003` | An unknown or out-of-range escape (`\q`, `"\xFF"`, `\u{D800}`) | The escape is kept as written |
| `L0004` | A suffixed literal too big for its type (`256u8`), a byte literal that is not one byte (`b'ab'`, `b'é'`) | The literal is kept |

<!-- test: fail:L0004 W1 -->
```keel
fn f() -> u8 = 256u8
```

`keel check --dump-tokens` prints the token stream, one token per line.

## SEE ALSO

[keel-syntax(7)](keel-syntax.7.md)
