// keel/types.h: the public interface of keel_types, and the only header other libraries may
// include. Responsibility: the type checker: bidirectional checking (KEEL-021), modes (KEEL-022),
// refinements and generics (later). Design: docs/architecture/05-type-checker.md. Rules:
// keel-types(7) TYPE CHECKING.
#pragma once

#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/hir.h"
#include "keel/resolve.h"
#include "keel/support.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace keel::types {

// The type representation lives in keel_hir (HIR nodes carry types and modes); the checker builds
// it.
using hir::fits;
using hir::int_info;
using hir::int_kind;
using hir::IntInfo;
using hir::IntKind;
using hir::Mode;
using hir::mode_name;
using hir::Type;
using hir::TypeId;
using hir::TypeKind;
using hir::TypeTable;

// A call `r.m(args)` of a method (KEEL-026): which method, and how it takes `self`.
struct MethodCall {
    resolve::DefId method;
    ast::SelfKind self = ast::SelfKind::None;
};

// `impl Trait for Type` (KEEL-028): which trait, for which type, where, and its methods by name.
struct TraitImpl {
    resolve::DefId trait;
    TypeId type;
    const ast::ImplItem* item = nullptr;
    std::vector<std::pair<Symbol, resolve::DefId>> methods;
    bool in_std = false; // std's: proven in the programs that use it
};

// The result of checking a module: a type for every expression it reached, and for every typed
// definition (parameters, locals, functions, consts, fields).
struct Typing {
    TypeTable types;
    std::unordered_map<const ast::Expr*, TypeId> exprs;
    std::unordered_map<resolve::DefId, TypeId> defs;
    // KEEL-125: each const parameter (`N` of `const N: usize`), as the Param its generic's
    // instances replace by a Const
    std::unordered_map<resolve::DefId, TypeId> const_params;
    std::unordered_map<const ast::Expr*, Mode> modes; // every expression's mode (KEEL-022)
    // KEEL-026: every struct and enum (the prelude's too); each method call; and what each name
    // the resolver left to the checker turned out to name: a bare variant (a NameExpr or a
    // pattern), a variant or struct named by a pattern, `Shape.Circle` or `Ring.new` (a FieldExpr).
    std::unordered_map<resolve::DefId, hir::Adt> adts;
    std::unordered_map<const ast::Expr*, MethodCall> methods;
    std::unordered_map<const void*, resolve::DefId> targets;
    // KEEL-080: each `p.add(n)` on a raw pointer, and each `slice_from_raw(_mut)(p, n)`
    std::unordered_set<const ast::CallExpr*> ptr_adds;
    std::unordered_set<const ast::CallExpr*> raw_slices;
    // KEEL-081: each `@export("name")` function's C symbol (keel-trusted(7) EXTERN C)
    std::unordered_map<const ast::FnItem*, std::string> exports;
    // KEEL-083 (keel-layout(7)): placement of functions and consts, and each size_of/align_of
    struct Placement {
        std::string section;        // @section(".name"), or empty
        std::uint32_t align = 0;    // @align(N) on a const, or 0
        bool naked = false;         // @naked on a function
        bool panic_handler = false; // @panic_handler on a function (KEEL-084)
        bool bitvector = false;     // @bitvector on a fn or lemma (KEEL-088)
    };
    std::unordered_map<const ast::Item*, Placement> placements;
    struct LayoutQuery {
        TypeId type;
        bool align = false; // align_of, else size_of
    };
    std::unordered_map<const ast::CallExpr*, LayoutQuery> layout_queries;
    // KEEL-096: each call or `+` that is an operation of seq, set or map
    std::unordered_map<const ast::Expr*, hir::SpecOp> spec_ops;
    // KEEL-090: each call of a generic method, with its type arguments (the impl's, then its own)
    std::unordered_map<const ast::Expr*, std::vector<TypeId>> instances;
    // KEEL-028: the traits and their impls; each trait method's and law's trait; each `==`, `!=`,
    // `<`, `<=`, `>` or `>=` that goes through Eq or Ord (lowering decides, per instance, whether
    // it is the machine's or a call); each generic function's bounds, per type parameter.
    std::unordered_map<resolve::DefId, const ast::TraitItem*> traits;
    std::vector<TraitImpl> impls;
    std::unordered_map<resolve::DefId, resolve::DefId> trait_of;
    std::unordered_map<const ast::Expr*, resolve::DefId> trait_ops;
    std::unordered_map<resolve::DefId, std::vector<std::vector<resolve::DefId>>> bounds;
    resolve::DefId eq_trait; // std.core's, when it is loaded
    resolve::DefId ord_trait;
    resolve::DefId
        drop_trait; // std.core's Drop: its impls' `drop` runs when a value goes (KEEL-073)
    [[nodiscard]] const TraitImpl* impl_of(resolve::DefId trait, TypeId type) const;
    [[nodiscard]] std::optional<TypeId> type_of(const ast::Expr& e) const;
};

// Checks every item of `module` (skipping items with syntax errors), reporting T0001 to T0006
// with expected and found types, and W0004, then modes: T0010 and T0012 (keel-errors(7)).
[[nodiscard]] Typing check(const ast::Module& module, const resolve::Resolution& resolution,
                           const Interner& names, DiagSink& diags);

// Lowers a checked module to HIR (KEEL-023): names become locals or items, `T.MAX` its value,
// `x += e` becomes `x = x + e`, comparison chains become `&&` with shared operands bound once.
// Meant for modules that checked without errors. The HIR takes over `typing.types`. A generic
// instantiated without end (`f<T>` calling `f<Pair<T, T>>`) is T0001 in `diags`, at the call
// that goes past kMaxInstanceDepth, or whose type arguments grow past 256 parts (keel-generics(7)).
inline constexpr std::size_t kMaxInstanceDepth = 32;
[[nodiscard]] hir::Module lower(const ast::Module& module, const resolve::Resolution& resolution,
                                const Interner& names, Typing& typing, DiagSink* diags = nullptr);

// Every expression in exec mode whose child is not: the pairs keel-contracts(7) MODES forbids.
// Found by its own walk of the AST, independent of how check() assigned modes (law TY-001).
[[nodiscard]] std::vector<const ast::Expr*> mode_violations(const ast::Module& module,
                                                            const Typing& typing);

} // namespace keel::types
