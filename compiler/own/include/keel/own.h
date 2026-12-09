// keel/own.h: the public interface of keel_own, and the only header other libraries may include.
// Responsibility: Ownership: KIR, moves, second-class borrows, drop elaboration.
// Design: docs/architecture/06-ownership.md · Implemented by: KEEL-070..075
#pragma once

#include "keel/diag.h"
#include "keel/hir.h"
#include "keel/support.h"

#include <cstdint>
#include <string>
#include <vector>

namespace keel::own {

// ---- KIR (KEEL-070; architecture 06 section 7): one control-flow graph per compiled function,
// for the dataflow of moves, borrows and drops. Built from the exec code of a lowered HIR module:
// ghost and spec code never run, so they are not in it.

using LocalId = std::uint32_t; // into Body::locals; 0 is the return value
using BlockId = std::uint32_t; // into Body::blocks; 0 is the entry

struct Local {
    Symbol name; // invalid for a temporary
    hir::TypeId type;
    hir::LocalId hir;    // the HIR local it stands for; invalid for the return value and temps
    bool is_mut = false; // `var`
    bool temp = false;   // made by lowering: no storage statements, no name
    Span span;
};

enum class ProjKind : std::uint8_t {
    Deref,        // *p
    Field,        // .field number `index`
    Index,        // [local `index_local`]: any element, which stands for the whole sequence
    VariantField, // payload `index` of variant `variant`: the place as that variant (after a test)
};

struct Proj {
    ProjKind kind = ProjKind::Deref;
    std::uint32_t index = 0;   // Field, VariantField
    std::uint32_t variant = 0; // VariantField
    LocalId index_local = 0;   // Index
    hir::TypeId type;          // the place's type after this projection
};

// A local and a path into it: `_3.1[_5]`, `(*_1).0`.
struct Place {
    LocalId local = 0;
    std::vector<Proj> projs;
};

enum class OperandKind : std::uint8_t {
    Place, // read the place (a copy or a move: the move analysis decides, KEEL-071)
    Const, // a literal or a const item: `constant`
    Fn,    // a function or a built-in, as a callee: `constant` is its Item or Builtin expression
};

struct Operand {
    OperandKind kind = OperandKind::Const;
    Place place;
    const hir::Expr* constant = nullptr;
    Span span; // the expression it was lowered from
};

enum class RvalueKind : std::uint8_t {
    Use,       // ops[0]
    Unary,     // unop ops[0] (not & or *: those are Ref and places)
    Binary,    // ops[0] binop ops[1] (not && or ||: those branch)
    Cast,      // ops[0] as the rvalue's type
    Ref,       // &place, or &mut place when is_mut
    Slice,     // &place[ops[0]..ops[1]] (..= when inclusive), &mut when is_mut: a fat reference
    Len,       // place.len
    Aggregate, // a struct (def), an enum variant (def, `variant`) or an array: ops in order
    Repeat,    // [ops[0]; n]
    Matches,   // does `pattern` match place: tags, literals and ranges read, nothing bound
    Opaque,    // a construct lowering does not carry yet (`?`, KEEL-027): it reads and moves
               // nothing the checker can see, so a program with one never builds (V0011)
    Asm,       // an asm (keel-trusted(7)): read ops (its ins, and its inouts' old values); the
               // value of an out or inout place it writes, or () for the asm itself
};

struct Rvalue {
    RvalueKind kind = RvalueKind::Use;
    hir::TypeId type; // of the value made
    std::vector<Operand> ops;
    Place place; // Ref, Slice, Len, Matches
    ast::UnOp unop = ast::UnOp::Neg;
    ast::BinOp binop = ast::BinOp::Add;
    bool is_mut = false;    // Ref, Slice
    bool inclusive = false; // Slice
    DefId def;              // Aggregate: the struct or the variant; invalid for an array
    std::uint32_t variant = 0;
    const hir::Pattern* pattern = nullptr; // Matches
};

enum class StmtKind : std::uint8_t {
    Assign,      // dest = rvalue
    Call,        // dest = callee(args), or no dest when has_dest is false (a () result)
    StorageLive, // a named local's scope begins (`let`)
    StorageDead, // ... and ends: the end of its block, or a jump out of it
    Drop,        // dest is dropped: its `drop`, then its parts' (drop elaboration, KEEL-073)
};

struct Stmt {
    StmtKind kind = StmtKind::Assign;
    Span span;
    Place dest;
    bool has_dest = true;
    Rvalue rvalue;             // Assign
    Operand callee;            // Call
    std::vector<Operand> args; // Call
    LocalId local = 0;         // StorageLive, StorageDead
};

enum class TermKind : std::uint8_t {
    None,        // not yet terminated: never in a finished body
    Goto,        // to `target`
    Branch,      // on cond: `target` if true, `other` if false
    Return,      // the function returns _0
    Unreachable, // no path continues: after a call that never returns, or past every match arm
};

struct Terminator {
    TermKind kind = TermKind::None;
    Operand cond;
    BlockId target = 0;
    BlockId other = 0;
    Span span;
};

struct Block {
    std::vector<Stmt> stmts;
    Terminator term;
};

struct Body {
    const hir::Function* fn = nullptr;
    std::vector<Local> locals;   // _0 the return value, then the parameters, then the rest
    std::vector<LocalId> params; // _1 .. _n
    std::vector<Block> blocks;   // bb0 the entry
};

struct Program {
    std::vector<Body> bodies; // one per exec function (tests included), in the HIR's order
};

// The KIR of every exec function of a module that type-checked.
[[nodiscard]] Program lower(const hir::Module& module);

// Is the KIR well formed? Every block terminated, every jump to a block, every place's local in
// range, every projection fitting its type. One line per problem; none means well formed.
[[nodiscard]] std::vector<std::string> validate(const Program& program, const hir::Module& module);

// ---- Drop elaboration (KEEL-073; keel-ownership(7) DROP, architecture 06 section 12)

// Inserts into an exec module (after erasure, so only code that runs) the drops keel-ownership(7)
// DROP gives: at each way out of a scope, of what it still owns; behind a flag where that depends
// on the path; of an assignment's old value; of temporaries at the end of their statement. It
// reports nothing: the ownership pass has accepted the program.
void elaborate_drops(hir::Module& module);

// Is each owned value of an elaborated program dropped or moved exactly once on every path, and
// never used after? One line per problem; none means it is. Lowered from the elaborated HIR.
[[nodiscard]] std::vector<std::string>
check_drops(const Program& program, const hir::Module& module, const Interner& names);

// ---- Moves (KEEL-071; keel-ownership(7) MOVES, architecture 06 section 8)

// keel-types(7) COPY AND MOVE: is every part of `t` plain data (no `&mut`, nothing that owns)?
[[nodiscard]] bool is_copy(const hir::Module& module, hir::TypeId t);

// Reports O0001 (a use of a value, or a part of one, that may have moved) and O0007 (a move out
// of a reference or an array element), each once per place and statement.
void check_moves(const Program& program, const hir::Module& module, const Interner& names,
                 DiagSink& sink);

// ---- Borrows (KEEL-072; keel-ownership(7) BORROWS, architecture 06 section 9)

// Does `t` contain a reference (`&T`, `&mut T`, `str`, ...)? Then it is second-class: it may not
// be stored in a field, a payload or an array element.
[[nodiscard]] bool is_second_class(const hir::Module& module, hir::TypeId t);

// Reports O0002, O0003 and O0004 (an access a live loan forbids; loans end at their reference's
// last use), O0005 (a second-class type stored) and O0006 (a returned reference that does not
// borrow from the first reference parameter).
void check_borrows(const Program& program, const hir::Module& module, const Interner& names,
                   DiagSink& sink);

// An ownership error found in an instance of a generic says which instance (keel-generics(7)):
// the generic's body is checked once per instance.
inline void note_instance(Diagnostic& d, const Body& b, const Interner& names) {
    if (b.fn != nullptr && !b.fn->instance.empty()) {
        d.with_note("in the instance `" + std::string(names.str(b.fn->name)) + b.fn->instance +
                    "`");
    }
}

// ---- The aliasing validator (KEEL-075; architecture 06 section 10)

// An access that a live loan forbids, found by the validator: on a program the borrow checker
// accepted, a checker bug (the driver makes it an internal compiler error in assertion builds).
struct AliasProblem {
    Span at;   // the access
    Span loan; // the loan it conflicts with
    std::string what;
    const hir::Function* function = nullptr;
};

// A second, independent check of what check_borrows checks for O0002 to O0004, computed
// differently (flow-sensitive holdings, a forward search for later uses). It accepts every
// program the checker accepts.
[[nodiscard]] std::vector<AliasProblem> check_aliasing(const Program& program,
                                                       const hir::Module& module);

// `--dump-kir` (keel-check(1)): readable, for debugging; not a stable format.
[[nodiscard]] std::string dump(const Program& program, const hir::Module& module,
                               const Interner& names);

} // namespace keel::own
