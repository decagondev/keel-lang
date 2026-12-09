---
title: keel-syntax(7)
section: manual
man: "7"
summary: The complete Keel grammar in EBNF, plus operator precedence.
---

# keel-syntax(7)

## NAME

keel-syntax: the grammar of Keel

**Available:** grows from W1 to W5. Each production is marked with the wave that implements it.

## NOTATION

`{ x }` means zero or more, `[ x ]` means optional, `|` means alternatives, and quoted text is literal. `NL` is a statement-ending newline (see [keel-lexical(7)](keel-lexical.7.md)). `SEP` is a `,` or a newline inside a declaration list.

## ITEMS

```ebnf
file        = { item } ;
item        = { attr } [ "pub" ] item_body ;
item_body   = fn | struct | enum | alias | trait | impl | law
            | const | use | extern | test ;

attr        = "@" ident [ "(" [ attr_arg { "," attr_arg } ] ")" ] ;       (* W5 *)
attr_arg    = literal | ident | expr ;

use         = "use" path [ "." "{" ident { "," ident } "}" ] ;     (* W1; braced list W3 *)
path        = ident { "." ident } ;

fn          = [ "spec" | "trusted" ] ( "fn" | "lemma" ) ident [ generics ]  (* modes W3 *)
              "(" [ param { "," param } ] ")" [ "->" type ]
              { contract } ( block | "=" expr ) ;                         (* W1 *)
param       = ident ":" type                                              (* W1 *)
            | [ "&" [ "mut" ] ] "self" ;                                  (* W3 *)
contract    = "requires" expr | "ensures" expr | "decreases" expr         (* W1 *)
            | "effects" "(" effect { "," effect } ")" ;                   (* W8 *)
generics    = "<" gparam { "," gparam } ">" ;                             (* W4 *)
gparam      = ident [ ":" path { "+" path } ] | "const" ident ":" type ;  (* const: W5 *)

struct      = "struct" ident [ generics ] "{" [ field { SEP field } ] "}"
              [ "invariant" expr ] ;                                      (* W3 *)
field       = [ "pub" ] ident ":" type ;
enum        = "enum" ident [ generics ] "{" variant { SEP variant } "}" ;  (* W3 *)
variant     = ident [ "(" type { "," type } ")" ] ;
alias       = "type" ident [ generics ] "=" type [ "where" expr ] ;       (* W3 *)

trait       = "trait" ident [ generics ] "{" { fn_sig | law } "}" ;       (* W4; generics later *)
fn_sig      = "fn" ident [ generics ] "(" [ param { "," param } ] ")"
              [ "->" type ] { contract } ;
impl        = "impl" [ generics ] [ path "for" ] type "{" { item } "}" ;   (* W3 *)

law         = "law" ident "(" [ param { "," param } ] ")" ":" expr
              [ "by" block ] ;                                            (* W3 *)
const       = "const" ident ":" type "=" expr ;                           (* W2 *)
            | "const" "_" [ ":" type ] "=" "assert" "(" expr ")" ;     (* W5: keel-layout(7) *)
extern      = "extern" string fn_sig ;                                    (* W5 *)
test        = "test" string block ;                                       (* W3 *)
```

An impl's items are indented. An item that starts in the first column is a top-level item, so it ends the impl. This is what keel-fmt(1) writes, and it means a lost `}` costs one message instead of swallowing every item after it:

```text
error[P0002]: expected `}` to close the impl, found `fn`
help: indent the impl's items, or close the impl with `}` before this item
```

## TYPES

```ebnf
type        = path [ "<" garg { "," garg } ">" ]       (* u32: W1; Option<u32>: W3 *)
            | "&" [ "mut" ] type                       (* references: W2 *)
            | "[" type ";" expr "]"                    (* array: W2 *)
            | "[" type "]"                             (* slice, behind &: W2 *)
            | "*" [ "mut" ] type                       (* raw pointer, trusted: W5 *)
            | "never" | "(" ")" ;                      (* W1 *)
garg        = type | int ;                             (* const argument Buf<64>: W5 *)
```

`Self` is a type in a `trait` (the type that implements it) and in an `impl` (the impl's type), from W4 (keel-generics(7) TRAITS).

**Closing type arguments.** The `>` that closes type arguments may be the first character of a longer token, which is then read as that `>` followed by the rest of it (W4):

| Written | Read as | Example |
|---|---|---|
| `>>` | `>` `>`, closing two levels | `Option<Option<u8>>` |
| `>=` | `>` `=`, closing a level before a body or a value | `fn f() -> Option<u32>= None` |
| `>>=` | `>` `>=`, then as above | `let x: Option<Option<u8>>= None` |

Only where type arguments are open: everywhere else `>>`, `>=` and `>>=` are the shift, the comparison and the compound assignment. `keel fmt` writes the space (`Option<u32> = None`).

## STATEMENTS

```ebnf
block       = "{" { stmt NL } [ expr ] "}" ;
stmt        = "let" pattern [ ":" type ] "=" expr        (* W1: pattern is ident or _ *)
            | "var" ident [ ":" type ] "=" expr                           (* W1 *)
            | "ghost" "let" ident [ ":" type ] "=" expr                   (* W3 *)
            | place assign_op expr                                        (* W1 *)
            | "while" expr { loop_clause } block                          (* W2 *)
            | "for" ident "in" expr { loop_clause } block                 (* W2 *)
            | "loop" block                                                (* W5 *)
            | "return" [ expr ]                                            (* W1 *)
            | "break" | "continue"                                        (* W2 *)
            | "assert" expr                                               (* W1 *)
            | "assume" expr                            (* W5: trusted code only, keel-trusted(7) *)
            | "reveal" path [ "with" "fuel" int ]                         (* W3 *)
            | "trusted" block                          (* W5: not verified, keel-trusted(7) *)
            | expr ;                                                      (* W1 *)
loop_clause = "invariant" expr | "decreases" expr ;
assign_op   = "=" | "+=" | "-=" | "*=" | "/=" | "%=" | "&=" | "|=" | "^=" | "<<=" | ">>=" ;
place       = ident { "." ident | "[" expr "]" } | "*" place ;
```

## EXPRESSIONS

```ebnf
expr        = binary ;            (* precedence table below *)
primary     = literal | path | "result" | "(" expr ")"                     (* W1 *)
            | "if" expr block [ "else" ( "if" ... | block ) ] | block      (* W1 *)
            | "self"                                                      (* W3 *)
            | "[" [ expr { "," expr } ] "]" | "[" expr ";" expr "]"     (* W2 *)
            | path "{" [ ident ":" expr { SEP ident ":" expr } ] "}"     (* struct literal: W3 *)
            | "match" expr "{" arm { SEP arm } "}"                         (* W3 *)
                        | "old" "(" expr ")"                                          (* W2 *)
            | quant                                                       (* W2 *)
            | "asm" "(" string { "," asm_operand } ")" ;                  (* W5, trusted *)
asm_operand = ( "in" | "out" | "inout" ) "(" ( "reg" | string ) ")" expr
            | "clobber" "(" string ")" ;                    (* keel-trusted(7) INLINE ASSEMBLY *)
arm         = pattern [ "if" expr ] "=>" expr ;
quant       = ( "forall" | "exists" ) binder [ "@trigger" "(" expr ")" ] ":" expr ;
                                          (* the body extends as far as it can *)
binder      = ident "in" expr                                  (* forall i in 0..n *)
            | "(" ident ":" type { "," ident ":" type } ")" ;  (* forall (x: int, y: int) *)
postfix     = primary { "." ident | "(" [ expr { "," expr } ] ")"         (* W1 *)
                      | "[" expr "]" | "?"                                 (* W1; ? W4 *)
                      | "::" "<" garg { "," garg } ">" } ;  (* type arguments, before "(": W4 *)
prefix      = { "-" | "!" | "*" | "&" [ "mut" ] } postfix ;               (* W1 *)
cast        = prefix { "as" path } ;          (* W1: a cast's type is a plain path *)
binary      = cast { binop cast } ;                   (* W1: precedence table below *)

pattern     = "_" | literal | ident | path [ "(" pattern { "," pattern } ")" ]   (* W3 *)
            | path "{" ident [ ":" pattern ] { "," ... } "}" | literal ".." literal ;
```

A struct literal is not allowed directly as an `if`/`while`/`match` condition or a `for` range (P0003). Wrap it in parentheses. Type arguments are written in types (`Option<u32>`, `Pair<u8, bool>`) and, when a call's cannot be inferred, after `::` before its arguments: `empty::<u32>()`, `x.into::<u64>()` (keel-generics(7) TYPE ARGUMENTS).

An `if`, a block, or a call is an expression, so it may appear anywhere a value is needed. The value of a block is its last expression; a block ending in a statement has type `()`. `if` without `else` has type `()`.

`a = b` is a statement, never an expression, so `if a = b` is a syntax error and not a silent assignment.

## PRECEDENCE

Lowest to highest:

| Level | Operators | Associativity |
|---|---|---|
| 1 | `<==>` | none (spec only) |
| 2 | `==>` | right (spec only) |
| 3 | `\|\|` | left |
| 4 | `&&` | left |
| 5 | `== != < <= > >=` | **chained**: `a < b <= c` is `a < b && b <= c` |
| 6 | `\|` | left |
| 7 | `^` | left |
| 8 | `&` | left |
| 9 | `<< >>` | left |
| 10 | `.. ..=` | none |
| 11 | `+ - +% -%` | left |
| 12 | `* / % *%` | left |
| 13 | `as` | left |
| 14 | prefix `- ! * & &mut` | right |
| 15 | postfix `. [] () ?` | left |

Read the table bottom-up: postfix binds tightest, then prefix, then `as`, then the binary levels.

| Source | Means |
|---|---|
| `-x.abs()` | `-(x.abs())`: postfix before prefix |
| `*p.len` | `*(p.len)` |
| `-x as u64` | `(-x) as u64`: prefix before `as` |
| `a * b as u64` | `a * (b as u64)`: `as` before binary operators |
| `x as u8 as u32` | `(x as u8) as u32` |
| `&mut a[i]` | `&mut (a[i])` |
| `a[i..j]` | a slice: the index is the range `i..j` |
| `f(x)?` | `?` applies to the call's result |

`&&x` is not two references; `&&` is always the logical operator. The type after `as` is a plain path (casts are between number types), so `x as u8 < y` compares and never opens type arguments. A line that starts with `as` begins a new statement, so put `as` at the end of the line when a cast must wrap.

Operators marked **none** cannot repeat without parentheses: `a .. b .. c` and `a <==> b <==> c` are P0005. `==>` groups to the right: `a ==> b ==> c` is `a ==> (b ==> c)`.

Bitwise operators bind tighter than comparisons, so `x & MASK == 0` means `(x & MASK) == 0`. This is a deliberate fix of a C pitfall.

## STABILITY

The syntax is frozen from 2026-11-27 (KEEL-110), so that the compiler can be written in Keel (W7). A change may add syntax. It may not change what a program that parses today means, nor make it stop parsing.

`tests/smoke/syntax-freeze/` holds a copy of std, the examples, the run tests, the proof corpus and the benchmarks as they were on that day, 122 files, with a hash of each file's syntax tree (`keel check --dump-ast`, with its diagnostics and exit status). CI fails when any of them parses differently. A deliberate break is a ticket of its own, approved by the project lead, and it rewrites the hashes with `tools/ci/syntax_freeze.py --write`.

## SEE ALSO

[keel-lexical(7)](keel-lexical.7.md), [keel-types(7)](keel-types.7.md), [keel-control(7)](keel-control.7.md)
