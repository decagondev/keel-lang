// keel-trusted(7), keel-build(1) PARANOID: which spec conditions compiled code can compute.
#include "keel/hir.h"

#include <algorithm>
#include <vector>

namespace keel::hir {

namespace {

// Can `a == b` of type t be computed in C: an integer, a bool, or an enum whose payloads are?
// NOLINTNEXTLINE(misc-no-recursion)
bool comparable(const Module& m, TypeId t) {
    const Type& x = m.types[m.types.base(t)];
    if (x.kind == TypeKind::Int || x.kind == TypeKind::Bool) {
        return true;
    }
    if (x.kind != TypeKind::Adt || !m.adts.contains(x.def) || !m.adts.at(x.def).is_enum) {
        return false;
    }
    for (const AdtVariant& v : m.adts.at(x.def).variants) {
        for (const TypeId p : v.payload) {
            const Type& pt = m.types[p];
            const TypeId concrete =
                pt.kind == TypeKind::Param && pt.len < x.params.size() ? x.params[pt.len] : p;
            if (m.types[concrete].kind == TypeKind::Param || !comparable(m, concrete)) {
                return false;
            }
        }
    }
    return true;
}

// NOLINTNEXTLINE(misc-no-recursion): through runnable()
bool all_runnable(const Module& m, const std::vector<const Expr*>& kids) {
    for (const Expr* k : kids) { // NOLINT(readability-use-anyofallof): a lambda would recurse
        if (k == nullptr || !runnable(m, *k)) {
            return false;
        }
    }
    return true;
}

} // namespace

// NOLINTNEXTLINE(misc-no-recursion)
bool runnable(const Module& m, const Expr& e) {
    switch (m.types[m.types.base(e.type)].kind) {
    case TypeKind::Bool:
    case TypeKind::Int:
    case TypeKind::Adt:
    case TypeKind::Array:
    case TypeKind::Slice:
    case TypeKind::Ref:
    case TypeKind::Ptr:
    case TypeKind::Str:
        break;
    case TypeKind::Unit:
    case TypeKind::Never:
    case TypeKind::Error:
    case TypeKind::Opaque:
    case TypeKind::MathInt:
    case TypeKind::Fn:
    case TypeKind::Range:
    case TypeKind::Refined:
    case TypeKind::Param:
    case TypeKind::Seq:
    case TypeKind::Set:
    case TypeKind::Map:
    case TypeKind::Const:
        return false;
    }
    using K = ExprKind;
    using B = ast::BinOp;
    if (e.kind == K::Int || e.kind == K::Bool) {
        return true;
    }
    if (e.kind == K::Local) {
        return m[e.local].mode == Mode::Exec;
    }
    if (e.kind == K::Item) { // a const; a function is a call's callee, and calls are not runnable
        return std::any_of(m.consts.begin(), m.consts.end(),
                           [&](const Const& c) { return c.def == e.def; });
    }
    if (e.kind == K::Unary) {
        const bool is_bool = m.types[m.types.base(e.type)].kind == TypeKind::Bool;
        return (e.unop == ast::UnOp::Deref || (e.unop == ast::UnOp::Not && is_bool)) &&
               all_runnable(m, e.kids);
    }
    if (e.kind == K::Binary) {
        if (e.binop == B::Eq || e.binop == B::Ne) {
            return comparable(m, e.kids[0]->type) && all_runnable(m, e.kids);
        }
        // arithmetic is mathematical in an assert, and ==> and <==> are spec-only: not these
        const bool plain = e.binop == B::And || e.binop == B::Or || e.binop == B::Lt ||
                           e.binop == B::Le || e.binop == B::Gt || e.binop == B::Ge;
        return plain && all_runnable(m, e.kids);
    }
    return (e.kind == K::Len || e.kind == K::Field || e.kind == K::Variant) &&
           all_runnable(m, e.kids);
}

} // namespace keel::hir
