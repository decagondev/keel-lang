// keel/ast.h: the public interface of keel_ast, and the only header other libraries may include.
// Responsibility: Syntax tree nodes, faithful to the source (used by parse, fmt, lsp).
// Design: docs/architecture/03-parser-and-ast.md · Implemented by: KEEL-012
//
// Every node lives in an Arena and is trivially destructible. A node is a base struct (Expr, Stmt,
// Type, Item) with a kind tag; `as<T>()` downcasts after checking the tag (no RTTI). Child lists
// are std::span views into the same arena. A node's span covers exactly its own tokens, and every
// child's span lies inside its parent's (law PARSE-002).
#pragma once

#include "keel/support.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace keel::ast {

enum class ExprKind : std::uint8_t {
    Error, // a syntax error was reported here; later stages skip the enclosing item
    Int,   // literal kinds keep the token text; decode with keel::lex::parse_int etc.
    Bool,
    Str,
    Byte,
    Name,
    Result,
    Paren, // kept, so fmt and the LSP see the source as written
    Unary, // - ! * & &mut
    Cast,  // x as T
    Binary,
    Chain, // a < b <= c: three or more operands, comparisons only
    Call,
    Field, // a.b: also how paths are spelled (io.println, u32.MAX); the resolver decides
    Index, // a[i]; a slice a[i..j] is an Index whose index is a range
    Try,   // e?
    If,
    Block,
    Array,     // [a, b, c]                                    (W2)
    Repeat,    // [value; count]                               (W2)
    Old,       // old(e): the value at function entry          (W2)
    Quant,     // forall/exists binder: body                   (W2)
    SelfValue, // self                                      (W3)
    StructLit, // Path { field: value, ... }                (W3)
    Match,     // match subject { pattern [if guard] => value, ... } (W3)
    Asm,       // asm("template", operands...): trusted only     (W5)
};
enum class StmtKind : std::uint8_t {
    Error,
    Let,
    Var,
    Assign,
    Expr,
    Return,
    Assert,
    While,
    For,
    Reveal, // reveal f [with fuel n]  (W3)
    Break,
    Continue,
    Assume,  // assume P: trusted code only (W5, keel-trusted(7))
    Trusted, // trusted { ... }: a block whose body is not verified (W5)
};
enum class TypeKind : std::uint8_t {
    Error,
    Named,
    Never,
    Unit,
    Ref,
    Array,
    Slice,
    Ptr,      // W5
    ConstArg, // an integer literal as a type argument: `Buf<64>` (KEEL-125)
};
enum class ItemKind : std::uint8_t {
    Error,
    Fn,
    Use,
    Const,
    Struct,
    Enum,
    Alias,
    Impl,
    Test,
    Law,
    Trait // W4 (KEEL-028)
}; // Struct.. W3
// A single identifier in a pattern is a Binding; the resolver decides if it names a variant.
enum class PatternKind : std::uint8_t {
    Error,
    Wildcard,
    Literal,
    Binding,
    Path,
    Tuple,
    Struct,
    Range
};
enum class SelfKind : std::uint8_t { None, Value, Ref, RefMut }; // self, &self, &mut self (W3)

// The precedence levels are in the parser's table (keel-syntax(7) PRECEDENCE).
enum class BinOp : std::uint8_t {
    Iff,
    Implies,
    Or,
    And, // <==> ==> || &&
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge, // comparisons (may form a Chain)
    BitOr,
    BitXor,
    BitAnd,
    Shl,
    Shr, // | ^ & << >>
    Range,
    RangeIncl, // .. ..=
    Add,
    Sub,
    AddWrap,
    SubWrap, // + - +% -%
    Mul,
    Div,
    Rem,
    MulWrap, // * / % *%
};
enum class UnOp : std::uint8_t { Neg, Not, Deref, Ref, RefMut }; // - ! * & &mut
enum class AssignOp : std::uint8_t {
    Set,
    Add,
    Sub,
    Mul,
    Div,
    Rem,
    BitAnd,
    BitOr,
    BitXor,
    Shl,
    Shr
};
enum class ContractKind : std::uint8_t { Requires, Ensures, Decreases };
enum class LoopClauseKind : std::uint8_t { Invariant, Decreases };

// keel-syntax(7) PRECEDENCE, the single source for the parser and the printer.
enum class Assoc : std::uint8_t { Left, Right, None, Chain };
struct OpInfo {
    int level; // 1 (<==>) to 12 (* / % *%)
    Assoc assoc;
};
[[nodiscard]] OpInfo op_info(BinOp op);
inline constexpr int kCastLevel = 13;    // x as T
inline constexpr int kPrefixLevel = 14;  // - ! * & &mut
inline constexpr int kPostfixLevel = 15; // calls, fields, indexing, ?

[[nodiscard]] std::string_view spelling(BinOp op);    // "<=", "+%"
[[nodiscard]] std::string_view spelling(AssignOp op); // "=", "+="
[[nodiscard]] std::string_view spelling(UnOp op);     // "-", "&mut"

struct Ident {
    Symbol name;
    Span span;
};

// `T: Ord + Copy`: one bound of a generic's type parameter number `param` (keel-generics(7)).
struct TypeBound {
    std::uint32_t param = 0;
    Ident name;
};

// ---- Node bases. Derived nodes add fields; `kinds` says which tags a derived struct accepts.

struct Expr {
    ExprKind kind = ExprKind::Error;
    Span span;
};
struct Stmt {
    StmtKind kind = StmtKind::Error;
    Span span;
};
struct Type {
    TypeKind kind = TypeKind::Error;
    Span span;
};
struct Pattern {
    PatternKind kind = PatternKind::Error;
    Span span;
};
// `@name` or `@name(args)` before an item (keel-layout(7), W5): `@export("kmain")`.
struct Attr {
    Ident name;
    std::span<const Expr* const> args;
    Span span; // from `@` to the `)` or the name
};
struct Item {
    ItemKind kind = ItemKind::Error;
    Span span; // from `pub` or the keyword to the last token; excludes the doc comment
    bool is_pub = false;
    bool is_trusted = false; // `trusted fn` (its body, if any, unproven: W5) or `trusted struct`
                             // (a built-in type, std's only in W4: KEEL-074)
    Span doc;                // the `///` lines before the item; empty (lo == hi) if none
    std::span<const Attr> attrs; // its attributes, in order (W5)
};

template <class T, class Base> [[nodiscard]] const T& as(const Base& node) {
    KEEL_ASSERT(T::accepts(node.kind), "AST downcast to the wrong node kind");
    return static_cast<const T&>(node);
}

// A parameter, also a quantifier's typed binder. A `self` parameter has self_kind != None, an
// invalid name and no type.
struct Param {
    Ident name;
    const Type* type = nullptr;
    Span span;
    SelfKind self_kind = SelfKind::None;
};

// ---- Expressions

struct LitExpr : Expr { // Int, Bool, Str, Byte
    Symbol text;        // token text for Int, Str, Byte; invalid for Bool
    bool value = false; // Bool only
    static bool accepts(ExprKind k) {
        return k == ExprKind::Int || k == ExprKind::Bool || k == ExprKind::Str ||
               k == ExprKind::Byte;
    }
};
struct NameExpr : Expr {
    Symbol name;
    static bool accepts(ExprKind k) { return k == ExprKind::Name; }
};
struct ParenExpr : Expr {
    const Expr* inner = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Paren; }
};
struct UnaryExpr : Expr {
    UnOp op = UnOp::Neg;
    Span op_span; // `&mut` covers both tokens
    const Expr* operand = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Unary; }
};
struct Type;
struct CastExpr : Expr {
    const Expr* value = nullptr;
    const Type* type = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Cast; }
};
struct BinaryExpr : Expr {
    BinOp op = BinOp::Add;
    Span op_span;
    const Expr* lhs = nullptr;
    const Expr* rhs = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Binary; }
};
struct ChainExpr : Expr { // operands.size() == ops.size() + 1, and ops.size() >= 2
    std::span<const Expr* const> operands;
    std::span<const BinOp> ops;
    std::span<const Span> op_spans;
    static bool accepts(ExprKind k) { return k == ExprKind::Chain; }
};
struct CallExpr : Expr {
    const Expr* callee = nullptr;
    std::span<const Type* const> type_args; // f::<u32>(x) (KEEL-027)
    std::span<const Expr* const> args;
    static bool accepts(ExprKind k) { return k == ExprKind::Call; }
};
struct FieldExpr : Expr {
    const Expr* base = nullptr;
    Ident field;
    static bool accepts(ExprKind k) { return k == ExprKind::Field; }
};
struct IndexExpr : Expr {
    const Expr* base = nullptr;
    const Expr* index = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Index; }
};
struct TryExpr : Expr {
    const Expr* inner = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Try; }
};
struct BlockExpr : Expr {
    std::span<const Stmt* const> stmts;
    const Expr* tail = nullptr; // the final expression without `;`, the block's value; may be null
    static bool accepts(ExprKind k) { return k == ExprKind::Block; }
};
struct IfExpr : Expr {
    const Expr* cond = nullptr;
    const BlockExpr* then = nullptr;
    const Expr* otherwise = nullptr; // a BlockExpr, an IfExpr (else if), or null
    static bool accepts(ExprKind k) { return k == ExprKind::If; }
};

struct ArrayExpr : Expr {
    std::span<const Expr* const> elems;
    static bool accepts(ExprKind k) { return k == ExprKind::Array; }
};
struct RepeatExpr : Expr {
    const Expr* value = nullptr;
    const Expr* count = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Repeat; }
};
struct OldExpr : Expr {
    const Expr* inner = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Old; }
};
struct QuantExpr : Expr {
    bool is_forall = true;
    Ident var;                     // `forall i in range`: the variable...
    const Expr* range = nullptr;   // ...and its range; null for a typed binder
    std::span<const Param> typed;  // `forall (x: int, y: int)`; empty for a range binder
    const Expr* trigger = nullptr; // @trigger(e); may be null
    const Expr* body = nullptr;
    static bool accepts(ExprKind k) { return k == ExprKind::Quant; }
};

// One operand of an asm (keel-trusted(7) INLINE ASSEMBLY).
enum class AsmDir : std::uint8_t { In, Out, InOut, Clobber };
struct AsmOperand {
    AsmDir dir = AsmDir::In;
    Symbol reg;                  // the register string, quotes included; invalid for `reg`
    Span reg_span;               // the `reg` or the string
    const Expr* value = nullptr; // In: the value; Out, InOut: the place; Clobber: null
    Span span;
};
[[nodiscard]] std::string_view spelling(AsmDir dir); // "in", "out", "inout", "clobber"
struct AsmExpr : Expr {
    Symbol tmpl; // the template string token, quotes included
    Span tmpl_span;
    std::span<const AsmOperand> operands;
    static bool accepts(ExprKind k) { return k == ExprKind::Asm; }
};

struct FieldInit { // `name: value` in a struct literal
    Ident name;
    const Expr* value = nullptr;
    Span span;
};
struct StructLitExpr : Expr {
    std::span<const Ident> path;
    std::span<const FieldInit> fields;
    static bool accepts(ExprKind k) { return k == ExprKind::StructLit; }
};
struct Arm {
    const Pattern* pattern = nullptr;
    const Expr* guard = nullptr; // may be null
    const Expr* body = nullptr;
    Span span;
};
struct MatchExpr : Expr {
    const Expr* subject = nullptr;
    std::span<const Arm> arms;
    static bool accepts(ExprKind k) { return k == ExprKind::Match; }
};

// ---- Patterns (W3)

struct LiteralPattern : Pattern { // 1, -1, "s", b'a', true
    const Expr* value = nullptr;
    static bool accepts(PatternKind k) { return k == PatternKind::Literal; }
};
struct BindingPattern : Pattern { // x (or a variant written without its enum: the resolver decides)
    Ident name;
    static bool accepts(PatternKind k) { return k == PatternKind::Binding; }
};
struct PathPattern : Pattern { // Shape.Empty
    std::span<const Ident> path;
    static bool accepts(PatternKind k) { return k == PatternKind::Path; }
};
struct TuplePattern : Pattern { // Rect(w, h)
    std::span<const Ident> path;
    std::span<const Pattern* const> elems;
    static bool accepts(PatternKind k) { return k == PatternKind::Tuple; }
};
struct FieldPattern {
    Ident name;
    const Pattern* pattern = nullptr; // null for the shorthand `{ x }`
    Span span;
};
struct StructPattern : Pattern { // Point { x, y: 0 }
    std::span<const Ident> path;
    std::span<const FieldPattern> fields;
    static bool accepts(PatternKind k) { return k == PatternKind::Struct; }
};
struct RangePattern : Pattern { // 0..9, b'a'..=b'z'
    const Expr* lo = nullptr;
    const Expr* hi = nullptr;
    bool inclusive = false;
    static bool accepts(PatternKind k) { return k == PatternKind::Range; }
};

// ---- Statements

struct LetStmt : Stmt { // let x: T = e, or let _ = e (name.name invalid); ghost let (W3)
    Ident name;
    bool is_ghost = false;
    const Type* type = nullptr; // may be null
    const Expr* init = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::Let; }
};
struct RevealStmt : Stmt { // reveal sorted, reveal reverse with fuel 2
    std::span<const Ident> path;
    Symbol fuel; // the fuel literal's text; invalid without `with fuel`
    static bool accepts(StmtKind k) { return k == StmtKind::Reveal; }
};
struct VarStmt : Stmt {
    Ident name;
    const Type* type = nullptr;
    const Expr* init = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::Var; }
};
struct AssignStmt : Stmt { // the place is any expression here; the resolver checks it is a place
    AssignOp op = AssignOp::Set;
    const Expr* place = nullptr;
    const Expr* value = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::Assign; }
};
struct ExprStmt : Stmt {
    const Expr* expr = nullptr;
    bool semicolon = false; // followed by `;`
    static bool accepts(StmtKind k) { return k == StmtKind::Expr; }
};
struct ReturnStmt : Stmt {
    const Expr* value = nullptr; // may be null
    static bool accepts(StmtKind k) { return k == StmtKind::Return; }
};
struct AssertStmt : Stmt {
    const Expr* cond = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::Assert; }
};
struct AssumeStmt : Stmt { // assume P (keel-trusted(7))
    const Expr* cond = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::Assume; }
};
struct TrustedStmt : Stmt { // trusted { ... } (keel-trusted(7))
    const BlockExpr* body = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::Trusted; }
};

struct LoopClause {
    LoopClauseKind kind = LoopClauseKind::Invariant;
    Span span;
    const Expr* expr = nullptr;
};
struct WhileStmt : Stmt {
    const Expr* cond = nullptr;
    std::span<const LoopClause> clauses;
    const BlockExpr* body = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::While; }
};
struct ForStmt : Stmt {
    Ident var;
    const Expr* range = nullptr;
    std::span<const LoopClause> clauses;
    const BlockExpr* body = nullptr;
    static bool accepts(StmtKind k) { return k == StmtKind::For; }
};

// ---- Types

struct NamedType : Type { // u32, std.io.File, Option<u32>
    std::span<const Ident> path;
    std::span<const Type* const> args; // type arguments (W3); empty for none
    static bool accepts(TypeKind k) { return k == TypeKind::Named; }
};

struct PtrType : Type { // *T, *mut T (keel-trusted(7))
    bool is_mut = false;
    const Type* inner = nullptr;
    static bool accepts(TypeKind k) { return k == TypeKind::Ptr; }
};
struct RefType : Type { // &T, &mut T
    bool is_mut = false;
    const Type* inner = nullptr;
    static bool accepts(TypeKind k) { return k == TypeKind::Ref; }
};
struct ArrayType : Type { // [T; n]
    const Type* elem = nullptr;
    const Expr* len = nullptr;
    static bool accepts(TypeKind k) { return k == TypeKind::Array; }
};
struct SliceType : Type { // [T]
    const Type* elem = nullptr;
    static bool accepts(TypeKind k) { return k == TypeKind::Slice; }
};
struct ConstArgType : Type {     // the 64 of `Buf<64>` or `f::<64>()` (KEEL-125)
    const Expr* value = nullptr; // an integer literal
    static bool accepts(TypeKind k) { return k == TypeKind::ConstArg; }
};
// `const N: usize` in a generic's parameter list: the `index`th of its type_params, which holds
// its name, and the type written for it (KEEL-125).
struct ConstParam {
    std::uint32_t index = 0;
    const Type* type = nullptr;
};

// ---- Items

struct Contract {
    ContractKind kind = ContractKind::Requires;
    Span span;
    const Expr* expr = nullptr;
};
struct FnItem : Item {
    Ident name;
    std::span<const Ident> type_params;       // fn max<T: Ord> (KEEL-090, KEEL-027)
    std::span<const ConstParam> const_params; // which of them are `const N: usize`
    std::span<const TypeBound> bounds;
    std::span<const Param> params;
    const Type* ret = nullptr; // null: returns ()
    std::span<const Contract> contracts;
    const Expr* body = nullptr; // a BlockExpr, or any expression for `= expr`
    bool expr_body = false;
    bool is_spec = false;   // spec fn, spec lemma (W3)
    bool is_lemma = false;  // lemma (W3)
    bool is_extern = false; // extern "C" fn: declared, written in C (keel-trusted(7), W5)
    Symbol abi;             // an extern's ABI string, quotes included (`"C"`)
    Span abi_span;
    static bool accepts(ItemKind k) { return k == ItemKind::Fn; }
};
struct LawItem : Item { // law name(params): rule [by { proof }]  (W3)
    Ident name;
    std::span<const Param> params;
    const Expr* rule = nullptr;
    const BlockExpr* proof = nullptr; // may be null
    static bool accepts(ItemKind k) { return k == ItemKind::Law; }
};
struct UseItem : Item {           // use a.b, or use a.b.{x, y} (KEEL-025)
    std::span<const Ident> path;  // the module
    std::span<const Ident> names; // the items in braces
    bool braces = false;          // `{ }` written (an empty list is a parse error)
    static bool accepts(ItemKind k) { return k == ItemKind::Use; }
};

struct ConstItem : Item { // const N: u32 = 64
    Ident name;
    const Type* type = nullptr;  // null in `const _ = assert(c)` without a type
    const Expr* value = nullptr; // a static assertion's condition when is_assert
    bool is_assert = false;      // `const _ [: ()] = assert(c)` (keel-layout(7), W5)
    static bool accepts(ItemKind k) { return k == ItemKind::Const; }
};

struct Field {
    bool is_pub = false;
    Ident name;
    const Type* type = nullptr;
    Span span;
};
struct StructItem : Item {
    Ident name;
    std::span<const Ident> type_params;       // struct Pair<A, B> (KEEL-027)
    std::span<const ConstParam> const_params; // which of them are `const N: usize`
    std::span<const TypeBound> bounds;
    std::span<const Field> fields;
    const Expr* invariant = nullptr; // may be null
    static bool accepts(ItemKind k) { return k == ItemKind::Struct; }
};
struct Variant {
    Ident name;
    std::span<const Type* const> payload;
    Span span;
};
struct EnumItem : Item {
    Ident name;
    std::span<const Ident> type_params;       // enum Maybe<T> (KEEL-027)
    std::span<const ConstParam> const_params; // which of them are `const N: usize`
    std::span<const TypeBound> bounds;
    std::span<const Variant> variants;
    static bool accepts(ItemKind k) { return k == ItemKind::Enum; }
};
struct AliasItem : Item { // type Port = u16 where self >= 1024
    Ident name;
    const Type* type = nullptr;
    const Expr* where = nullptr; // may be null
    static bool accepts(ItemKind k) { return k == ItemKind::Alias; }
};
struct ImplItem : Item {                      // impl[<T, ...>] [Trait for] Type { items }
    std::span<const Ident> type_params;       // impl<T> Option<T> (KEEL-090)
    std::span<const ConstParam> const_params; // which of them are `const N: usize`
    std::span<const TypeBound> bounds;
    std::span<const Ident> trait_path; // empty for an inherent impl
    const Type* type = nullptr;
    std::span<const Item* const> items;
    static bool accepts(ItemKind k) { return k == ItemKind::Impl; }
};
struct TraitItem
    : Item { // trait Ord { fn cmp(&self, other: &Self) -> Ordering  law ... } (KEEL-028)
    Ident name;
    std::span<const Ident> type_params; // T0001: generic traits come later
    std::span<const Item* const> items; // FnItems (body null: a signature) and LawItems
    static bool accepts(ItemKind k) { return k == ItemKind::Trait; }
};
struct TestItem : Item { // test "name" { ... }
    Symbol name;         // the string token's text, quotes included
    const BlockExpr* body = nullptr;
    static bool accepts(ItemKind k) { return k == ItemKind::Test; }
};

struct Module {
    FileId file;
    Span span; // the whole file
    std::span<const Item* const> items;
};

// ---- Traversal: one walk serves --dump-ast and the laws, so they see the same tree.

struct NodeInfo {
    std::string_view kind; // "fn", "binary", "param", ...
    std::string label;     // name, operator or literal text; may be empty
    Span span;
    std::size_t depth = 0; // module is 0
};
using NodeFn = void (*)(const NodeInfo& node, void* context);
void walk(const Module& module, const Interner& names, NodeFn visit, void* context);
template <class F> void walk(const Module& module, const Interner& names, const F& visit) {
    walk(
        module, names,
        [](const NodeInfo& node, void* context) { (*static_cast<const F*>(context))(node); },
        const_cast<void*>(static_cast<const void*>(&visit))); // NOLINT(*-const-cast): read only
}

// True when the item contains an Error node anywhere. Later stages skip such items whole: the
// parser already reported the problem, and checking a half-parsed item only invents more errors
// (KEEL-015: one mistake, one diagnostic).
[[nodiscard]] bool has_errors(const Item& item, const Interner& names);

// `keel check --dump-ast`: one node per line, indented two spaces per level:
//   <kind>[ <label>] <line>:<col>-<line>:<col>
[[nodiscard]] std::string dump(const Module& module, const SourceMap& sources,
                               const Interner& names);

// The expression with every operator's grouping made explicit (law PARSE-008): `(a + (b * c))`,
// `(lo <= i < hi)` for a chain, `(-x)`, `(x as u8)`, `(a[i])`, `(f(x)?)`, `(io.println(s))`.
// Source parentheses add nothing (the grouping is already shown); `if` and blocks print as `if…`
// and `{…}`.
[[nodiscard]] std::string parenthesize(const Expr& expr, const Interner& names);

} // namespace keel::ast
