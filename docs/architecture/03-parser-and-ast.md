---
title: Parser and AST
section: architecture
summary: Recursive descent for items and statements, Pratt parsing for expressions, error recovery and the AST.
---

# Parser and AST

**Input:** tokens. **Output:** `ast::Module` (arena-allocated) plus diagnostics.

## 1. Strategy

- **Recursive descent** for items, statements, types and patterns. Each grammar rule is one function named after the rule (`parse_fn`, `parse_while`).
- **Pratt (precedence climbing)** for expressions. One table drives all binary operators, so adding an operator is a one-line change (open/closed).
- **No backtracking.** The grammar is LL(1) except for one place, where `<` after an identifier in type position starts generics. It is resolved by context, because expression and type positions are separate entry points.

```mermaid
flowchart TD
    M["parse_module"] --> I{"item keyword?"}
    I -->|"fn"| F["parse_fn"]
    I -->|"struct / enum / type"| T["parse_type_decl"]
    I -->|"law / lemma / spec fn"| L["parse_spec_item"]
    I -->|"impl / trait"| IM["parse_impl / parse_trait"]
    I -->|"use / const / extern"| U["parse_use / parse_const / parse_extern"]
    I -->|"test"| TS["parse_test"]
    F --> SIG["parse_params, parse_type"]
    F --> CON["parse_contracts: requires / ensures / decreases"]
    F --> BODY{"= or {"}
    BODY -->|"="| E["parse_expr (Pratt)"]
    BODY -->|"{"| B["parse_block"]
    B --> S["parse_stmt"]
    S --> E
    S --> W["parse_while: invariant, decreases"]
    S --> FOR["parse_for"]
    S --> LET["parse_let / var"]
    E --> P["parse_prefix: literal, name, (, [, if, match, forall, exists, old"]
    E --> IN["parse_infix by precedence table"]
```

## 2. Operator precedence (lowest to highest)

| Level | Operators | Assoc | Notes |
|---|---|---|---|
| 1 | `<==>` | none | spec only |
| 2 | `==>` | right | spec only |
| 3 | `\|\|` | left | |
| 4 | `&&` | left | |
| 5 | `== != < <= > >=` | **chain** | `a <= b < c` means `a <= b && b < c` |
| 6 | `\|` | left | |
| 7 | `^` | left | |
| 8 | `&` | left | |
| 9 | `<< >>` | left | |
| 10 | `.. ..=` | none | ranges |
| 11 | `+ - +% -%` | left | |
| 12 | `* / % *%` | left | |
| 13 | `as` | left | casts; parsed as a postfix-like loop after the prefix level |
| 14 | prefix `- ! * & &mut` | right | `*` dereferences |
| 15 | postfix `.f` `[i]` `[a..b]` `(args)` `?` | left | `?` propagates `None`/`Err` |

Bitwise operators bind **tighter** than comparisons, so `x & MASK == 0` means `(x & MASK) == 0`. This fixes a classic C pitfall.

Comparison chaining is deliberate. `lo <= i < hi` is the most common shape of a contract, and Python has shown that people read it correctly.

## 3. AST

```mermaid
classDiagram
    class Module {
        +FileId file
        +vector~Item*~ items
    }
    class Item {
        <<abstract>>
        +ItemKind kind
        +Span span
        +bool is_pub
        +vector~Attr~ attrs
        +DocText doc
    }
    class FnDecl {
        +Symbol name
        +vector~GenericParam~ generics
        +vector~Param~ params
        +TypeExpr* ret
        +vector~Contract~ contracts
        +FnMode mode
        +Expr* body
    }
    class StructDecl {
        +Symbol name
        +vector~Field~ fields
        +Expr* invariant
    }
    class EnumDecl
    class TypeAlias {
        +TypeExpr* base
        +Expr* refinement
    }
    class LawDecl {
        +Symbol name
        +vector~Param~ params
        +Expr* claim
        +Block* proof
    }
    class Contract {
        +ContractKind kind
        +Expr* expr
    }
    class Expr {
        <<abstract>>
        +ExprKind kind
        +Span span
    }
    class Stmt {
        <<abstract>>
        +StmtKind kind
        +Span span
    }
    Module --> Item
    Item <|-- FnDecl
    Item <|-- StructDecl
    Item <|-- EnumDecl
    Item <|-- TypeAlias
    Item <|-- LawDecl
    FnDecl --> Contract
    FnDecl --> Expr
    Contract --> Expr
    LawDecl --> Expr
```

`FnMode` is one of `Exec` (normal), `Spec` (`spec fn`, math only, never compiled), `Lemma` (`lemma`, ghost, proves something) or `Trusted` (body unverified, contract assumed).

Node kinds (all `enum class`, visited with `switch`):

- **Expr**: `IntLit, BoolLit, StrLit, Name, Path, Unary, Binary, Chain, Call, MethodCall, Field, Index, Range, If, Match, Block, StructLit, ArrayLit, Cast, Try, Old, Result, Forall, Exists, Asm`. References are `Unary` with `Ref`/`RefMut` (no separate `Ref` node). W2 adds `Array`, `Repeat`, `Old`, `Quant` (a range binder `forall i in r` or a typed binder `forall (x: T, …)`, plus an optional trigger), the statements `While`/`For` with `LoopClause`s, `Break`, `Continue`, the types `Ref`, `Array`, `Slice`, and `Const` items (KEEL-016); a slice `a[i..j]` is `Index` whose index is a `..` range, so HIR, not the parser, decides what slicing means; method calls are `Call(Field(...))` until the resolver knows the receiver type.
- **Stmt**: `Let, Var, Assign, CompoundAssign, ExprStmt, While, For, Return, Break, Continue, Assert, Assume, GhostLet, LemmaCall`
- **Pattern**: `Wildcard, Binding, Literal, Tuple, Variant, Struct, Range`
- **TypeExpr**: `Named, Generic, Ref, RefMut, Array, Slice, RawPtr, Fn, Never`

The AST is **faithful to the source**. It keeps parentheses and doc comments so `keel fmt` and the LSP can work from it. Desugaring happens in HIR, not here.

**In C++** (`keel/ast.h`, KEEL-012): each node is a base struct (`Expr`, `Stmt`, `Type`, `Item`) with a kind tag and a `Span`, and derived structs add fields. `ast::as<T>(node)` downcasts after checking the tag, since there is no RTTI. Nodes live in an `Arena` and child lists are `std::span`s into it. Paths are not a separate expression: `io.println` is `Field(Name io, println)`, and the resolver decides what a dotted name means. A function's `= expr` body is just an expression with `expr_body = true`.

**One precedence table.** `ast::op_info(BinOp)` gives each operator's level and associativity. The parser maps tokens to operators and reads the rest from it, and so does the printer, so they cannot disagree about grouping (KEEL-014).

**One traversal.** `ast::walk` visits every node in source order. `--dump-ast` and the parser laws are both built on it, so a node the walker forgot shows up as a missing line in a reviewed golden, and `-Wswitch-enum` stops the build until a new node kind is handled.

**Where expressions end.** The parser never reads `nl_before`. It asks `lex::statement_breaks` (NL-002), and a statement-ending newline also ends the expression in progress. Only tokens that would *continue* an expression (an infix operator, `(` of a call, `.` of a field) check for a break; an operand never does, because after an operator rule 1 has already kept the line open.

**Closing type arguments (KEEL-126).** A `>` that closes type arguments may be the first character of `>>`, `>=` or `>>=` (keel-syntax(7) TYPES). `close_angle` then splits the token: its first `>` closes this level, and the rest (`>`, `=` or `>=`) becomes the current token, held in `rest_`. `peek()` returns it, `bump()` consumes it and moves past the original token, `prev_end()` ends the type at the rest's start, so spans still nest (PARSE-002), and `at_break()` is false inside a token. The lexer's tokens are never changed. `>>` and `>>=` split only with two levels open, so with one level they are an error, as before. This replaced the `pending_gt_` counter, which could owe a `>` but not leave an `=`.

## 4. Error recovery

```mermaid
flowchart LR
    err["unexpected token"] --> rep["report P-code with expected set"]
    rep --> sync{"sync point"}
    sync -->|"in block"| nl["skip to next newline at same brace depth"]
    sync -->|"in item list"| item["skip to next item keyword at depth 0"]
    sync -->|"in parens"| close["skip to matching close bracket"]
    nl --> cont["insert Error node, continue"]
    item --> cont
    close --> cont
```

`Error` nodes propagate silently: later stages skip anything containing an `Error` node, so one typo gives one diagnostic, not twenty.

What KEEL-012 implements, and KEEL-015 completes:

- **Quiet after an error.** After reporting, the parser stays quiet for the rest of the statement: what follows is fallout. A new statement, a new item, or a `,` in a list starts loud again. A token the lexer rejected, or an unterminated literal, counts as the statement's error.
- **Items always start fresh.** A line starting with an item keyword ends every open construct: a block, a list, parentheses. `lex::statement_breaks` resets its bracket tracker there too, so an unclosed `(` cannot hide the newlines of the rest of the file. Parser code asks `lex::starts_item_line`, never `nl_before` (NL-002).
- **Did-you-mean hints** for a keyword one edit away (`require`, `lte`, `fun`).
- **`ast::has_errors(item)`**, so later stages skip a broken item whole.
- **Proof:** 30 realistic typos in `tests/regress/parse/typos/`, each giving exactly one diagnostic at a position computed from the token, not counted by hand. Law PARSE-009 (locality) checks one-token edits in random programs.

- **At most one diagnostic per token position**, so a missing token is reported once even when several rules notice.
- **Sync points:** the end of the statement (a break or `}` at the same depth), the next item keyword at the start of a line, or the next `,`/closer inside a list. Syncing from a statement's first token always skips that token, so recovery makes progress.
- **Every loop consumes a token or exits.** That is asserted in assertion builds, and still recovered from in release.
- **A nesting limit of 256 levels** (P0006). Recursive descent recurses once per level, so without a limit a file of 100 000 `(` overflows the stack. Over the limit, the parser reports once and skips the over-deep region, so the enclosing levels unwind without more errors. Every rule that can recur counts a level: an expression, a prefix operator, a block, an `if`, a type, a pattern, and an impl's or a trait's body. The last three were added in KEEL-112 (BUG-0071). Until then, `& & … u8`, `Option<Option<…>>`, `A(A(…))` and indented `impl A {` lines nested without limit and overflowed the stack.

## 5. Interface

```cpp
namespace keel::parse {
  const ast::Module& parse(FileId, std::span<const lex::Token>, const Interner&, Arena&, DiagSink&);
}
```

It always returns a whole module; errors are reported to the sink and leave `Error` nodes. `keel check --dump-ast` (KEEL-050) prints this format for golden tests, and `keel check --stop-after=parse` reports the parser's diagnostics alone. `tests/tools/parsedump` remains for the two views `keel` does not offer: `--parens` (PARSE-008) and `--print` (until `keel fmt`, KEEL-100).

## 6. Laws

The IDs are rows in `living/ASSURANCE_LEDGER.md`. The checks live in `tests/harness/parse_oracle.h`, shared by the property tests and `tests/fuzz/parse/`.

- **PARSE-001 Print/parse round-trip**: `parse(print(ast)) ≅ ast` for every generated AST, with no diagnostics, and printing the result again gives the same text. `≅` means the same structure, ignoring spans, source parentheses and a `;` that does not change meaning (`tests/harness/ast_equiv.h`). The generator (`tests/harness/ast_gen.h`) produces a value description of any W1 tree, which a builder turns into arena nodes. The parse fuzz target also round-trips every input that parses without errors (KEEL-014).
- **PARSE-002 Span nesting**: a child's span lies inside its parent's, and siblings are in source order without overlap. The rule that makes this hold: a node whose first child is an expression starts where that child starts (it may be an empty error node), and a node that consumed nothing shares its error child's empty span.
- **PARSE-003 Totality**: `parse` terminates on any token stream, however deep. Fuzzed, with progress asserted in every loop and the nesting limit. The fuzzer never built 100 000 nested types or patterns, so BUG-0071 went unseen until keelc's parser had to prove the same thing (13-bootstrap.md section 8): there, every recursion needs a measure, and three had none in the C++.
- **PARSE-004 No silent errors**: a tree with an `Error` node comes with at least one error diagnostic.
- **PARSE-005**: every manual example tagged W1 parses. **PARSE-006**: precedence follows the table. **PARSE-007**: each P code has a regress test.
- **fmt is idempotent**: `fmt(fmt(src)) == fmt(src)` (KEEL-014 onward).

## 7. As built: attributes and extern (KEEL-081)

`item()` reads `{ attr }` before `pub`: `ast::Attr` holds a name, expression arguments and a span, and the meaning is the checker's. `extern_fn()` reads `extern`, the ABI string and a fn signature, with `extern_` set so that a missing body is accepted and a `...` is reported (P0002). The details are in 14-systems-layer.md section 6.
