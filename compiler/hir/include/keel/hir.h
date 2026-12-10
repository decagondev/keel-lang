// keel/hir.h: the public interface of keel_hir, and the only header other libraries may include.
// Responsibility: the high-level IR: a typed, desugared tree in which every expression has a type
// and a mode, plus the types themselves and an independent validator. Design:
// docs/architecture/05-type-checker.md section 6 · Implemented by: KEEL-023
#pragma once

#include "keel/ast.h"
#include "keel/support.h"

#include <deque>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace keel::hir {

// ---- Types (built by keel_types; hash-consed, so TypeId equality is type equality)

enum class TypeKind : std::uint8_t {
    Error,  // a mistake already reported: compatible with everything, so it reports nothing more
    Opaque, // not typed yet: imports (KEEL-025), arrays and refs (KEEL-024), structs and enums
            // (KEEL-026). Compatible with everything, so later waves cannot cause false errors.
    Unit,
    Never,
    Bool,
    Str,
    Int,     // a machine integer (IntKind)
    MathInt, // int or nat (spec-only; KEEL-022 enforces where)
    Fn,      // params -> ret
    Array,   // [params[0]; len] (KEEL-024); params[1] is the length as a type: a Const, or
             // in a generic a const parameter's Param, when len is 0 (KEEL-125)
    Slice,   // [params[0]]
    Ref,     // &params[0], or &mut if is_mut
    Ptr,     // *params[0], or *mut if is_mut: a raw pointer (keel-trusted(7), KEEL-080)
    Range,   // a..b or a..=b over params[0]
    Adt,     // a struct or enum `def`, with type arguments `params` (KEEL-026: only the prelude's
             // Option and Result take any in W3)
    Refined, // the alias `def`: params[0] plus a predicate the prover owns (KEEL-026, KEEL-040)
    Param,   // generic parameter number `len` of an ADT's description (Option's T); never a
             // value's type
    Seq,     // seq<params[0]>: spec-only (std.spec(3), KEEL-096)
    Set,     // set<params[0]>
    Map,     // map<params[0], params[1]>
    Const,   // the number `len` as a type argument: `Buf<64>`, an array's length (KEEL-125);
             // never a value's type
};
enum class IntKind : std::uint8_t { I8, I16, I32, I64, Isize, U8, U16, U32, U64, Usize };

struct IntInfo {
    std::string_view name;
    unsigned bits;
    bool is_signed;
};
[[nodiscard]] IntInfo int_info(IntKind kind) noexcept;
[[nodiscard]] std::optional<IntKind> int_kind(std::string_view name) noexcept; // "u8" -> U8
// Does `value` (negated if `negative`) fit `kind`? usize and isize are 64-bit here.
[[nodiscard]] bool fits(IntKind kind, std::uint64_t value, bool negative) noexcept;

using TypeId = Id<struct TypeTag>;

struct Type {
    TypeKind kind = TypeKind::Error;
    IntKind int_kind = IntKind::I32; // Int
    bool nat = false;                // MathInt: nat rather than int
    std::vector<TypeId> params;      // Fn; the element of Array, Slice, Range; what a Ref is to
    TypeId ret;                      // Fn
    std::uint64_t len = 0;           // Array, Const; Param: its index
    bool is_mut = false;             // Ref, Ptr
    DefId def;                       // Adt, Refined
    std::string label;               // Adt, Refined, Param: the name written, for messages
    friend bool operator==(const Type&, const Type&) = default;
};

// Hash-consed: one TypeId per distinct type, so TypeId equality is type equality.
class TypeTable {
  public:
    TypeTable();
    TypeId intern(const Type& written); // an array's len set from its length (KEEL-125)
    [[nodiscard]] const Type& operator[](TypeId id) const;
    [[nodiscard]] std::size_t size() const noexcept { return types_.size(); }
    [[nodiscard]] std::string name(TypeId id) const; // "u32", "fn(u8, bool) -> ()"

    [[nodiscard]] TypeId error() const noexcept { return error_; }
    [[nodiscard]] TypeId opaque() const noexcept { return opaque_; }
    [[nodiscard]] TypeId unit() const noexcept { return unit_; }
    [[nodiscard]] TypeId never() const noexcept { return never_; }
    [[nodiscard]] TypeId boolean() const noexcept { return bool_; }
    [[nodiscard]] TypeId str() const noexcept { return str_; }
    [[nodiscard]] TypeId byte() const noexcept { return byte_; } // u8: what a str is made of
    TypeId integer(IntKind kind);
    TypeId math(bool nat);
    TypeId fn(std::vector<TypeId> params, TypeId ret);
    TypeId array(TypeId elem, std::uint64_t len);
    // `[elem; length]` for a length type: a Const, or a const parameter's Param (KEEL-125).
    TypeId array_of(TypeId elem, TypeId length);
    TypeId constant(std::uint64_t value); // the Const `value`
    TypeId slice(TypeId elem);
    TypeId seq(TypeId elem); // KEEL-096
    TypeId set(TypeId elem);
    TypeId map(TypeId key, TypeId value);
    TypeId ref(TypeId to, bool is_mut);
    TypeId ptr(TypeId to, bool is_mut);
    TypeId range(TypeId elem);
    TypeId adt(DefId def, std::string name, std::vector<TypeId> args);
    TypeId refined(TypeId base, DefId alias, std::string name);
    TypeId param(std::uint64_t index, std::string name);
    // `t` with each Param replaced by `args` (an ADT description's payload, for one instance).
    TypeId substitute(TypeId id, const std::vector<TypeId>& args);
    // substitute's answer when the table already holds it, else `id` itself: for passes that
    // only read the table. Lowering interns every instance's field and payload types
    // (close_instances), so for those it is the answer.
    [[nodiscard]] TypeId substituted(TypeId id, const std::vector<TypeId>& args) const;
    // `t` without refinements, at the top: what the type checker operates on (keel-types(7)).
    [[nodiscard]] TypeId base(TypeId id) const;
    // `t` with every refinement replaced by its base, at any depth (`&[Port; 4]` -> `&[u16; 4]`).
    TypeId strip_refinements(TypeId id);
    [[nodiscard]] bool has_refinement(TypeId id) const;

  private:
    [[nodiscard]] static std::vector<std::uint32_t> key(const Type& t);
    std::vector<Type> types_;
    std::map<std::vector<std::uint32_t>, TypeId> index_;
    TypeId error_, opaque_, unit_, never_, bool_, str_, byte_;
};

// keel-contracts(7) MODES: exec values may flow into ghost and spec code, never back (KEEL-022).
enum class Mode : std::uint8_t { Exec, Ghost, Spec };
[[nodiscard]] std::string_view mode_name(Mode mode) noexcept; // "exec", "ghost", "spec"

// ---- The tree (KEEL-023). Lowered from the typed AST by keel_types; see docs/architecture
// 05-type-checker.md section 6 for the desugarings.

using LocalId = Id<struct LocalTag>;

// A struct or enum, as the type checker found it (KEEL-026): what its fields or variants hold.
// Payloads of a generic enum (Option, Result) use Param types, filled in per instance with
// TypeTable::substitute.
struct AdtField {
    Symbol name;
    DefId def;
    TypeId type;
    bool is_pub = false;
    DefId
        refinement; // the alias whose `where` the field's values satisfy, if it has one (KEEL-040)
    Span span;      // its type, as written (KEEL-072: O0005 points at it)
};
struct AdtVariant {
    Symbol name;
    DefId def;
    std::vector<TypeId> payload;
    std::vector<Span> payload_spans; // each payload's type, as written; none for the prelude's
};
struct Expr;

// A claim about one value, `self` (KEEL-040): a struct's `invariant`, or a refinement's `where`.
// `body` is a spec bool over the local `self`; null when there is none.
struct Predicate {
    LocalId self;
    const Expr* body = nullptr;
};

// A type the compiler represents itself (std.vec(3), std.box(3), KEEL-074): a `trusted struct`
// of std. In proofs a Vec<T> is a seq<T> and a Box<T> a T; in C, a buffer the runtime owns.
enum class Builtin : std::uint8_t { None, Vec, Box, Reg };

struct Adt {
    DefId def;
    Builtin builtin = Builtin::None;
    Symbol name;
    bool is_enum = false;
    std::size_t generics = 0;         // the number of type parameters
    std::vector<AdtField> fields;     // a struct's, in declaration order
    std::vector<AdtVariant> variants; // an enum's, in declaration order
    Predicate invariant;              // a struct's `invariant`, if it has one
    // a generic struct's invariant again for each instance, its type arguments in place: its
    // self of the instance's type, a const parameter its number (KEEL-125, BUG-0054)
    std::vector<std::pair<TypeId, Predicate>> instance_invariants;
    std::uint32_t module = 0; // its module (KEEL-025); 0 for the prelude's
    DefId drop; // its `impl Drop`'s `drop` (KEEL-073): run when a value is dropped; invalid if none
    bool repr_c = false;     // @repr(C): C's layout (keel-layout(7), KEEL-083)
    bool packed = false;     // @packed: every field at alignment 1
    std::uint32_t align = 0; // @align(N), or 0
};

struct Local {
    Symbol name; // invalid for a temporary the lowering introduced
    TypeId type;
    Mode mode = Mode::Exec;
    bool is_mut = false;
    Span span;
    DefId refinement; // declared of a refinement type: the alias (KEEL-040); invalid if not
};

enum class ExprKind : std::uint8_t {
    Int,     // value, negative; `u32.MAX` arrives here as its value
    Bool,    // value != 0
    Str,     // text
    Local,   // local
    Item,    // def: a function, const or built-in
    Unary,   // unop, kids[0]
    Binary,  // binop, kids[0], kids[1]; a comparison chain arrives as && of these
    Cast,    // kids[0] to type
    Call,    // kids[0] callee, kids[1..] arguments
    If,      // kids[0] cond, kids[1] then, kids[2] else (optional)
    Block,   // stmts, then kids[0] the value (optional)
    Result,  // the return value, in `ensures`
    Old,     // kids[0], in `ensures` and loop invariants
    Index,   // kids[0] indexed by kids[1] (a usize, or a range for a slice) (KEEL-024)
    Array,   // kids: the elements
    Repeat,  // kids[0], value times
    Len,     // kids[0].len
    Builtin, // text: a function of the W1 built-in module std.io (std.io(3)); typed fn(..) -> ()
    Quant, // kids[0] the body; binders, range (`in lo..hi`, else typed binders), trigger (KEEL-037)
    StructLit, // def the struct; kids the field values in declaration order (KEEL-026)
    Field,     // kids[0].field number `value` (def the field); kids[0] a struct or a ref to one
    Variant,   // def the variant, number `value` of the type's enum; kids its payload
    Match,     // kids[0] the subject (a value or a ref to one), then `arms`
    SpecOp,    // an operation of seq, set or map, SpecOp `value`; kids its operands (KEEL-096)
    Opaque,    // a construct a later ticket lowers (`?`, ...); origin only
    Temp,      // kids[0] stored in `local`, which this is then as a place: a temporary that needs
               // dropping where it is not moved (drop elaboration, KEEL-073; only in exec HIR)
    Asm,       // text the template token; asm_ops; kids: each in's value, each out's or inout's
               // place, in written order (keel-trusted(7), KEEL-082); typed ()
};

// The operations of the spec-only types (std.spec(3)) that are not indexing, slicing or `.len`.
// The receiver is kids[0]; `s + t` on sequences is SeqConcat.
enum class SpecOp : std::uint8_t {
    SeqUpdate,   // s.update(i, v)
    SeqPush,     // s.push(v)
    SeqConcat,   // s + t
    SeqEmpty,    // seq.empty()
    SeqOf,       // seq.of(a): an array's or slice's elements
    SetContains, // s.contains(x)
    SetInsert,   // s.insert(x)
    SetRemove,   // s.remove(x)
    SetSubset,   // s.subset(t)
    SetEmpty,    // set.empty()
    MapContains, // m.contains(k)
    MapInsert,   // m.insert(k, v)
    MapRemove,   // m.remove(k)
    MapKeys,     // m.keys()
    MapEmpty,    // map.empty()
};
[[nodiscard]] std::string_view spec_op_name(SpecOp op) noexcept; // "seq.push"

// ---- Patterns (KEEL-026; keel-control(7) MATCH)

enum class PatternKind : std::uint8_t {
    Wildcard, // _
    Binding,  // local: binds the whole value
    Literal,  // an integer (value, negative) or a bool (value != 0)
    Range,    // lo..hi or lo..=hi over integers: value/negative and hi/hi_negative, inclusive
    Variant,  // def the variant, number `index` of its enum; kids its payload's patterns
    Struct,   // def the struct; kids one per field in declaration order (a Wildcard if not named)
};
struct Pattern {
    PatternKind kind = PatternKind::Wildcard;
    TypeId type; // what it matches (references stripped)
    Span span;
    LocalId local;           // Binding
    std::uint64_t value = 0; // Literal, Range's low end
    bool negative = false;
    std::uint64_t hi = 0; // Range's high end
    bool hi_negative = false;
    bool inclusive = false;
    DefId def;             // Variant, Struct
    std::size_t index = 0; // Variant
    std::vector<const Pattern*> kids;
};

struct Expr;
struct Arm {
    const Pattern* pattern = nullptr;
    const Expr* guard = nullptr; // may be null
    const Expr* body = nullptr;
    Span span;
};

struct Stmt;

// One asm operand (keel-trusted(7) INLINE ASSEMBLY): its direction, and the register it names
// (empty: one the C compiler chooses, `reg`). A clobber's reg is what it clobbers.
struct AsmOperand {
    ast::AsmDir dir = ast::AsmDir::In;
    std::string reg;
};

struct Expr {
    ExprKind kind = ExprKind::Opaque;
    TypeId type;
    Mode mode = Mode::Exec;
    Span span;
    std::uint64_t value = 0; // Int, Bool
    bool negative = false;   // Int
    Symbol text;             // Str; Item: its name, for dumps
    LocalId local;           // Local
    DefId def;               // Item
    ast::UnOp unop = ast::UnOp::Neg;
    ast::BinOp binop = ast::BinOp::Add;
    std::vector<const Expr*> kids;
    std::vector<const Stmt*> stmts; // Block
    bool trusted = false;           // Block: `trusted { ... }`, not verified (keel-trusted(7))
    // Quant: forall or exists, its bound locals (one for `i in lo..hi`), the range (a Binary
    // `..`/`..=`, or null for typed binders), and the @trigger (or null: chosen automatically).
    bool is_forall = true;
    std::vector<LocalId> binders;
    const Expr* range = nullptr;
    const Expr* trigger = nullptr;
    std::vector<Arm> arms;             // Match
    std::vector<AsmOperand> asm_ops;   // Asm: in written order; kids hold the non-clobbers' values
    const ast::Expr* origin = nullptr; // what it was lowered from (null for a desugaring's parts)
};

enum class StmtKind : std::uint8_t {
    Let,
    Assign,
    Expr,
    Return,
    Assert,
    Assume, // assume `value` (keel-trusted(7)): believed, never proven; ghost
    While,
    Break,
    Continue,
    Drop, // drop `place` (a local, a field of one, or `*r`) if `local` (a bool flag) is invalid
          // or true (drop elaboration, KEEL-073; only in exec HIR)
    Opaque
};

struct Stmt {
    StmtKind kind = StmtKind::Opaque;
    Span span;
    Mode mode = Mode::Exec; // Ghost: a lemma called as a statement (Expr, value a Call)
    LocalId local;          // Let: the new local (its Local says ghost or not); Drop: its flag
    // Assign: a Local, an Index or a `*p`. For `p op= v` the value is `p op v`, whose left kid is
    // this same node: the place is evaluated once, and read before it is written.
    const Expr* place = nullptr;
    const Expr* value = nullptr; // Let init, Assign value, Expr, Return (may be null), Assert
    std::vector<const Expr*> invariants; // While
    const Expr* decreases = nullptr;     // While (may be null)
    const Expr* body = nullptr;          // While
    const Stmt* step = nullptr;          // While: after the body and after `continue` (a `for`)
    const ast::Stmt* origin = nullptr;
};

struct Function {
    DefId def;
    Symbol name;
    Mode mode = Mode::Exec; // exec fn; spec fn; lemma (ghost body)
    std::vector<LocalId> params;
    TypeId ret;
    std::vector<const Expr*> requires_, ensures, decreases;
    const Expr* body = nullptr;
    Span span;
    DefId ret_refinement; // returns a refinement type: the alias (KEEL-040); invalid if not
    // KEEL-041 (keel-spec(7)):
    bool is_law = false;      // a law: its body is the `by` block (or null), its one ensures the
                              // rule, its parameters range over their types; proven as V0013
    bool transparent = false; // a pure exec fn with an `=` body: specs of the module see its body
    std::vector<std::pair<DefId, unsigned>> reveals; // `reveal f with fuel n` in its body (n >= 1)
    std::uint32_t module = 0;   // which module of the package defines it (KEEL-025)
    bool is_pub = false;        // `pub`: a law is a fact for importers only then (keel-modules(7))
    std::string instance;       // a generic's instance: its type arguments, `<u32>` (KEEL-090);
                                // `def` is then a DefId of its own, past the resolver's
    DefId generic;              // an instance's generic, which `reveal f` names (KEEL-092)
    bool unverified = false;    // a `trusted fn` with a body: compiled, not proven (KEEL-080)
    bool is_extern = false;     // extern "C" fn: written in C, called by its symbol (KEEL-081)
    bool naked = false;         // @naked: no prologue or epilogue; its body only asm (KEEL-083)
    bool panic_handler = false; // @panic_handler: called on panic when freestanding (KEEL-084)
    bool bitvector = false;     // @bitvector: proven in bit-vectors (keel-proving(7), KEEL-088)
    std::string export_name;    // `@export("name")`: C may call it as `name` (KEEL-081)
    std::vector<const Expr*> entry_checks; // erased: an export's `requires`, run when C calls
    std::string section; // @section(".name"): its code there (keel-layout(7), KEEL-083)
    std::string owner;   // a method's: its impl's type as written, `Ring`, `Option`, `u32`, so two
                         // types' methods of one name stay apart in C (BUG-0040)
    std::string trait_law; // a trait's law for one impl's type, `Ord.antisymmetric` (KEEL-028):
                           // proven as T0020 at the impl (`span`), a fact everywhere once proven
    // Drop elaboration (KEEL-073): each flag (a bool local) and what it says is still to drop,
    // a local or a field path of one, so a checker can follow it (architecture 06 section 12).
    struct DropFlag {
        LocalId flag;
        LocalId owner;
        std::vector<std::uint32_t> fields;
    };
    std::vector<DropFlag> drop_flags;
    // A generic instance's type arguments, as types: those `instance` shows. cgen names the
    // instance by them, each with its module, as the displayed names are not (BUG-0085).
    std::vector<TypeId> instance_args;
    // A `trusted fn` of std with no body (KEEL-074): its contract is assumed, never proven, and the
    // backend writes its C. `body` is null.
    bool trusted = false;
    Symbol test_name; // a `test "name" { }` block: its string token, quotes included; such a
                      // function has no `name`, no parameters and returns () (KEEL-060)
    [[nodiscard]] bool is_test() const noexcept { return test_name.valid(); }
};

// An item lowering does not carry yet, whose claims the prover must still report rather than skip
// (P1: nothing is skipped): a law, a test block (KEEL-044, BUG-0029).
struct Deferred {
    Span span;
    std::string what; // "laws are proved from W3 (KEEL-041)"
};

struct Const {
    DefId def;
    Symbol name;
    TypeId type;
    const Expr* value = nullptr; // a static assertion's condition when is_assert
    bool is_assert = false;      // `const _ = assert(c)`: checked when compiled (keel-layout(7))
    std::string section;         // @section(".name"): stored there (KEEL-083)
    std::uint32_t align = 0;     // @align(N): stored at that alignment
};

// One package's HIR: every module's functions, each knowing its module (KEEL-025). Nodes live in
// deques so their addresses never change.
struct Module {
    // The package's modules (resolve::Resolution::modules, imports): names, by index (the root's
    // is empty), and the modules each one `use`s directly.
    std::vector<std::string> modules{std::string()};
    std::vector<std::vector<std::uint32_t>> imports{{}};
    TypeTable types;
    std::vector<Local> locals; // indexed by LocalId
    std::vector<Function> functions;
    std::vector<Const> consts;
    std::vector<Deferred> deferred;      // reported by keel prove as V0011, never skipped
    std::vector<Symbol> unused_generics; // generic functions no code uses: never instantiated,
                                         // so never proved (keel-generics(7), KEEL-027)
    std::unordered_map<DefId, Adt> adts; // every struct and enum, the prelude's too (KEEL-026)
    // Lowering's: each size_of/align_of literal, with the type it measures, until it is filled
    // in once every Adt is known (keel-layout(7), KEEL-083). In a generic instance, the call that
    // made it, where an instance at a type with no C layout is reported (KEEL-085).
    struct LayoutLiteral {
        Expr* expr = nullptr;
        TypeId type;
        bool align = false;
        std::optional<Span> instance_at;
    };
    std::vector<LayoutLiteral> layout_literals;
    // What each instance of a built-in type is in proofs (KEEL-074): Vec<T> a seq<T>, Box<T> a T.
    std::unordered_map<TypeId, TypeId> models;
    std::unordered_map<DefId, Predicate> refinements; // each alias with a `where` (KEEL-040)
    std::deque<Expr> exprs;
    std::deque<Stmt> stmts;
    std::deque<Pattern> patterns;

    Pattern& pattern(PatternKind kind, TypeId type, Span span) {
        Pattern& p = patterns.emplace_back();
        p.kind = kind;
        p.type = type;
        p.span = span;
        return p;
    }
    Expr& expr(ExprKind kind, TypeId type, Mode mode, Span span) {
        Expr& e = exprs.emplace_back();
        e.kind = kind;
        e.type = type;
        e.mode = mode;
        e.span = span;
        return e;
    }
    Stmt& stmt(StmtKind kind, Span span) {
        Stmt& s = stmts.emplace_back();
        s.kind = kind;
        s.span = span;
        return s;
    }
    LocalId local(const Local& l) {
        locals.push_back(l);
        return LocalId(static_cast<LocalId::Raw>(locals.size() - 1));
    }
    [[nodiscard]] const Local& operator[](LocalId id) const { return locals.at(id.raw()); }
};

// Does a value of `t` need dropping (keel-ownership(7) DROP, KEEL-073): is there an ADT with a
// `drop` in it, in a field, a payload or an array's element? References own nothing.
[[nodiscard]] bool needs_drop(const Module& module, TypeId t);
// Interns each field's and payload's type of every instance of a generic struct or enum in the
// table (`[u8; 64]` for Buf<64>'s `[u8; N]`, KEEL-125), so that TypeTable::substituted finds
// them: lowering's last step.
void close_instances(Module& module);
// Does field number `field` of the struct `t` (an instance, so a generic's arguments count)?
[[nodiscard]] bool field_needs_drop(const Module& module, TypeId t, std::size_t field);

// Re-checks a module against the typing and mode rules, from the HIR alone (keel-types(7),
// keel-contracts(7)): every expression typed and not an error, operand and branch types agree,
// calls match signatures, exec expressions have only exec parts, literals fit. Each problem is one
// line; none means valid. `opaque` (if given) receives the number of Opaque nodes, which are valid.
[[nodiscard]] std::vector<std::string> validate(const Module& module,
                                                std::size_t* opaque = nullptr);

// A readable dump: `keel check --dump-hir` (KEEL-050) and goldens.
[[nodiscard]] std::string dump(const Module& module, const Interner& names);

// Would `e`, a spec condition, compute in C exactly what it means in the proof? A paranoid
// assert (keel-build(1)) and an export's `requires` checked at run time (keel-trusted(7)) must be.
[[nodiscard]] bool runnable(const Module& module, const Expr& e);

// The bytes a string literal's token text (quotes and keel-lexical(7) escapes) stands for.
[[nodiscard]] std::string string_bytes(std::string_view token);

// keel-layout(7): a C-layout type's size and alignment on x86_64 and riscv64 (LP64), or nullopt
// for a type without one (Keel's own layout is not a promise).
struct Layout {
    std::uint64_t size = 0;
    std::uint64_t align = 1;
};
[[nodiscard]] std::optional<Layout> layout(const Module& module, TypeId t);

// An asm template (decoded) as text and operand references, in order: `{0}`, `{}` (the one after
// the last) and `{{`/`}}` (keel-trusted(7) INLINE ASSEMBLY). nullopt, or why it is malformed.
struct AsmPiece {
    std::string text;          // literal text, when operand < 0
    std::int32_t operand = -1; // the operand referred to
};
[[nodiscard]] std::optional<std::string> split_asm(std::string_view tmpl, std::size_t operands,
                                                   std::vector<AsmPiece>& pieces);

} // namespace keel::hir
