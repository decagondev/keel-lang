// The HIR validator and dump (KEEL-023). The validator knows nothing of the checker: it re-derives
// each typing and mode rule (keel-types(7) TYPE CHECKING, keel-contracts(7) MODES) from the HIR
// alone, so a lowering or checking mistake that produces a wrong tree is caught here (law HIR-001).
#include "keel/hir.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace keel::hir {

namespace {

using ast::BinOp;

bool is_logic(BinOp op) {
    return op == BinOp::And || op == BinOp::Or || op == BinOp::Implies || op == BinOp::Iff;
}
bool is_compare(BinOp op) {
    return op == BinOp::Eq || op == BinOp::Ne || op == BinOp::Lt || op == BinOp::Le ||
           op == BinOp::Gt || op == BinOp::Ge;
}
bool is_shift(BinOp op) {
    return op == BinOp::Shl || op == BinOp::Shr;
}

// NOLINTBEGIN(misc-no-recursion): HIR depth is the AST's, bounded by the parser (P0006)
class Validator {
  public:
    Validator(const Module& m, std::size_t* opaque) : m_(&m), opaque_(opaque) {}

    std::vector<std::string> run() {
        for (const Function& f : m_->functions) {
            fn_ = &f;
            where_ = "fn " + std::to_string(f.def.raw());
            for (const LocalId p : f.params) {
                typed((*m_)[p].type, "parameter");
            }
            for (const auto* list : {&f.requires_, &f.ensures, &f.decreases}) {
                for (const Expr* c : *list) {
                    expr(*c, Mode::Spec);
                }
            }
            for (const Expr* c : f.requires_) {
                expect_bool(*c, "requires");
            }
            for (const Expr* c : f.ensures) {
                expect_bool(*c, "ensures");
            }
            if (f.body != nullptr) {
                expr(*f.body, f.mode);
                fits_in(f.ret, *f.body, f.mode, "the body");
            }
        }
        fn_ = nullptr;
        invariants();
        for (const auto& [def, p] : m_->refinements) {
            where_ = "where " + std::to_string(def.raw());
            predicate(p, "");
        }
        for (const Const& c : m_->consts) {
            where_ = "const " + std::to_string(c.def.raw());
            expr(*c.value, Mode::Exec);
            fits_in(c.type, *c.value, Mode::Exec, "the value");
        }
        return std::move(problems_);
    }

  private:
    // KEEL-040: each invariant and `where` is a spec bool over its self, of the right type; a
    // generic struct's, once per instance, over that instance (KEEL-125).
    void invariants() {
        for (const auto& [def, a] : m_->adts) {
            if (a.invariant.body != nullptr) {
                where_ = "invariant " + std::to_string(def.raw());
                predicate(a.invariant, m_->types.name(a.invariant.body->type));
                const TypeId self = (*m_)[a.invariant.self].type;
                if (kind(self) != TypeKind::Adt || ty(self).def != def) {
                    problems_.push_back(where_ + ": its self is not its struct");
                }
            }
            for (const auto& [t, p] : a.instance_invariants) { // KEEL-125
                where_ = "invariant of " + m_->types.name(t);
                predicate(p, m_->types.name(p.body->type));
                if ((*m_)[p.self].type != t) {
                    problems_.push_back(where_ + ": its self is not that instance");
                }
            }
        }
    }

    void predicate(const Predicate& p, const std::string& /*type*/) {
        if (p.body == nullptr || !p.self.valid() || p.self.raw() >= m_->locals.size()) {
            problems_.push_back(where_ + ": a predicate without a body or a self");
            return;
        }
        expr(*p.body, Mode::Spec);
        expect_bool(*p.body, "a predicate");
    }

    // ---- Helpers

    [[nodiscard]] const Type& ty(TypeId t) const { return m_->types[t]; }
    [[nodiscard]] TypeKind kind(TypeId t) const { return ty(t).kind; }
    [[nodiscard]] bool opaque(TypeId t) const { return kind(t) == TypeKind::Opaque; }
    [[nodiscard]] bool integer(TypeId t) const {
        return kind(t) == TypeKind::Int || kind(t) == TypeKind::MathInt || opaque(t);
    }
    // `found` may stand where `want` is expected (keel-types(7)): equal, never, opaque, or two
    // integers in a spec or ghost context.
    // NOLINTNEXTLINE(misc-no-recursion): a collection's elements
    [[nodiscard]] bool fits(TypeId want, TypeId found, Mode ctx) const {
        return want == found || kind(found) == TypeKind::Never || opaque(want) || opaque(found) ||
               (ctx != Mode::Exec && integer(want) && integer(found)) || coerces(want, found) ||
               (ctx != Mode::Exec && same_collection(want, found));
    }
    // A seq<u8> is a seq<int> in specs (KEEL-096); so is a set or a map of compatible elements.
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool same_collection(TypeId want, TypeId found) const {
        const TypeKind k = kind(want);
        if ((k != TypeKind::Seq && k != TypeKind::Set && k != TypeKind::Map) || kind(found) != k) {
            return false;
        }
        for (std::size_t i = 0; i < ty(want).params.size(); ++i) {
            if (!fits(ty(want).params[i], ty(found).params[i], Mode::Spec)) {
                return false;
            }
        }
        return true;
    }

    // &[T; n] as &[T], &mut T as &T: the checker's coercions (keel-types(7)).
    [[nodiscard]] bool coerces(TypeId want, TypeId found) const {
        if (kind(want) != TypeKind::Ref || kind(found) != TypeKind::Ref ||
            (ty(want).is_mut && !ty(found).is_mut)) {
            return false;
        }
        const TypeId to = ty(want).params[0];
        const TypeId from = ty(found).params[0];
        return to == from || (kind(to) == TypeKind::Slice && kind(from) == TypeKind::Array &&
                              ty(to).params[0] == ty(from).params[0]);
    }

    void problem(const Expr& e, const std::string& what) {
        problems_.push_back(where_ + " @" + std::to_string(e.span.lo) + ": " + what);
    }
    void typed(TypeId t, const char* what) {
        if (!t.valid() || kind(t) == TypeKind::Error) {
            problems_.push_back(where_ + ": " + what + " has no type");
        }
    }
    void fits_in(TypeId want, const Expr& e, Mode ctx, const char* what) {
        if (!fits(want, e.type, ctx)) {
            problem(e, std::string(what) + " is " + m_->types.name(e.type) + ", not " +
                           m_->types.name(want));
        }
    }
    void expect_bool(const Expr& e, const char* what) {
        if (kind(e.type) != TypeKind::Bool && !opaque(e.type)) {
            problem(e, std::string(what) + " is " + m_->types.name(e.type) + ", not bool");
        }
    }

    // ---- Expressions: ctx is the context's mode; an exec expression's parts are exec

    void expr(const Expr& e, Mode ctx) {
        if (!e.type.valid() || kind(e.type) == TypeKind::Error) {
            problem(e, "an expression has no type, or an error type");
            return;
        }
        if (ctx == Mode::Exec && e.mode != Mode::Exec) {
            problem(e, "a " + std::string(mode_name(e.mode)) + " expression in compiled code");
        }
        if (e.kind == ExprKind::Opaque) {
            if (opaque_ != nullptr) {
                ++*opaque_;
            }
            return;
        }
        for (const Expr* k : e.kids) {
            if (k == nullptr) {
                problem(e, "a missing part");
                return;
            }
            expr(*k, e.mode == Mode::Exec ? Mode::Exec : higher(ctx, e.mode));
        }
        for (const Stmt* s : e.stmts) {
            stmt(*s, higher(ctx, e.mode));
        }
        for (const Expr* part : {e.range, e.trigger}) { // a quantifier's, outside its kids
            if (part != nullptr) {
                expr(*part, Mode::Spec);
            }
        }
        rule(e, higher(ctx, e.mode));
    }

    static Mode higher(Mode a, Mode b) { return static_cast<int>(a) > static_cast<int>(b) ? a : b; }

    // The typing rule of one expression, given its parts are valid.
    void rule(const Expr& e, Mode ctx) {
        switch (e.kind) {
        case ExprKind::Int:
            if (kind(e.type) == TypeKind::Int &&
                !hir::fits(ty(e.type).int_kind, e.value, e.negative)) {
                problem(e, "a literal that does not fit " + m_->types.name(e.type));
            } else if (!integer(e.type)) {
                problem(e, "an integer literal typed " + m_->types.name(e.type));
            }
            return;
        case ExprKind::Bool:
            expect_bool(e, "a bool literal");
            return;
        case ExprKind::Str:
            if (kind(e.type) != TypeKind::Str) {
                problem(e, "a string literal typed " + m_->types.name(e.type));
            }
            return;
        case ExprKind::Local:
            if (!e.local.valid() || e.local.raw() >= m_->locals.size()) {
                problem(e, "an unknown local");
            } else if ((*m_)[e.local].type != e.type) {
                problem(e, "a local read as " + m_->types.name(e.type) + " but declared " +
                               m_->types.name((*m_)[e.local].type));
            }
            return;
        case ExprKind::Item:
            if (!e.def.valid()) {
                problem(e, "an item with no definition");
            }
            return;
        case ExprKind::Builtin:
            if (!e.text.valid() || kind(e.type) != TypeKind::Fn) {
                problem(e, "a built-in that is not a named function");
            }
            return;
        case ExprKind::Unary:
            unary(e);
            return;
        case ExprKind::Binary:
            binary(e, ctx);
            return;
        case ExprKind::Cast:
            if (!(integer(e.kids[0]->type) && integer(e.type)) &&
                !pointer_cast(e.kids[0]->type, e.type)) {
                problem(e, "a cast between " + m_->types.name(e.kids[0]->type) + " and " +
                               m_->types.name(e.type));
            }
            return;
        case ExprKind::Call:
            call(e, ctx);
            return;
        case ExprKind::If:
        case ExprKind::Block:
            branches(e, ctx);
            return;
        case ExprKind::Result:
            if (fn_ != nullptr && !fits(fn_->ret, e.type, Mode::Spec)) {
                problem(e, "`result` typed " + m_->types.name(e.type));
            }
            return;
        case ExprKind::Old:
            fits_in(e.kids[0]->type, e, ctx, "`old`");
            return;
        case ExprKind::Index:
        case ExprKind::Array:
        case ExprKind::Repeat:
        case ExprKind::Len:
            sequence(e, ctx);
            return;
        case ExprKind::Quant:
            quantifier(e);
            return;
        case ExprKind::StructLit:
        case ExprKind::Field:
        case ExprKind::Variant:
            datatype(e, ctx);
            return;
        case ExprKind::Match:
            match(e, ctx);
            return;
        case ExprKind::SpecOp:
            spec_op(e, ctx);
            return;
        case ExprKind::Opaque:
            return;
        case ExprKind::Asm: // keel-trusted(7) INLINE ASSEMBLY: exec, (), each out an assignable
            asm_rule(e);
            return;
        case ExprKind::Temp: // drop elaboration's (KEEL-073): its local holds its value
            if (e.kids.size() != 1 || e.mode != Mode::Exec || !e.local.valid() ||
                e.local.raw() >= m_->locals.size() || (*m_)[e.local].type != e.type ||
                e.kids[0]->type != e.type) {
                problem(e, "a temporary that is not one exec value stored in a local of its type");
            }
            return;
        }
    }

    // ---- seq, set and map (KEEL-096): spec-only, each operation with its operand and result
    // types (std.spec(3))

    [[nodiscard]] TypeKind collection(TypeId t) const {
        while (kind(t) == TypeKind::Ref) {
            t = ty(t).params[0];
        }
        return kind(t);
    }
    [[nodiscard]] TypeId stripped(TypeId t) const {
        while (kind(t) == TypeKind::Ref) {
            t = ty(t).params[0];
        }
        return t;
    }

    void spec_op(const Expr& e, Mode ctx) {
        if (ctx == Mode::Exec) {
            problem(e, "a seq, set or map operation in compiled code");
        }
        const auto op = static_cast<SpecOp>(e.value);
        const auto want = [&](std::size_t n, TypeKind result) {
            if (e.kids.size() != n) {
                problem(e, std::string(spec_op_name(op)) + " with " +
                               std::to_string(e.kids.size()) + " operands");
                return false;
            }
            if (kind(e.type) != result) {
                problem(e, std::string(spec_op_name(op)) + " typed " + m_->types.name(e.type));
                return false;
            }
            return true;
        };
        switch (op) {
        case SpecOp::SeqUpdate:
            (void)want(3, TypeKind::Seq);
            return;
        case SpecOp::SeqPush:
        case SpecOp::SeqConcat:
            (void)want(2, TypeKind::Seq);
            return;
        case SpecOp::SeqEmpty:
            (void)want(0, TypeKind::Seq);
            return;
        case SpecOp::SeqOf:
            if (want(1, TypeKind::Seq) && element(e.kids[0]->type) != ty(e.type).params[0]) {
                problem(e, "seq.of of " + m_->types.name(e.kids[0]->type) + " typed " +
                               m_->types.name(e.type));
            }
            return;
        case SpecOp::SetContains:
        case SpecOp::SetSubset:
        case SpecOp::MapContains:
            (void)want(2, TypeKind::Bool);
            return;
        case SpecOp::SetInsert:
        case SpecOp::SetRemove:
            (void)want(2, TypeKind::Set);
            return;
        case SpecOp::SetEmpty:
            (void)want(0, TypeKind::Set);
            return;
        case SpecOp::MapInsert:
            (void)want(3, TypeKind::Map);
            return;
        case SpecOp::MapRemove:
            (void)want(2, TypeKind::Map);
            return;
        case SpecOp::MapKeys:
            (void)want(1, TypeKind::Set);
            return;
        case SpecOp::MapEmpty:
            (void)want(0, TypeKind::Map);
            return;
        }
        problem(e, "an unknown seq, set or map operation");
    }

    // ---- Structs and enums (KEEL-026): checked against the module's ADT descriptions

    [[nodiscard]] TypeId deref(TypeId t) const {
        while (kind(t) == TypeKind::Ref) {
            t = ty(t).params[0];
        }
        return t;
    }
    [[nodiscard]] const Adt* adt_of(TypeId t) const {
        if (kind(t) != TypeKind::Adt) {
            return nullptr;
        }
        const auto it = m_->adts.find(ty(t).def);
        return it == m_->adts.end() ? nullptr : &it->second;
    }
    // Is `found` the generic payload type `want` with the type's arguments `args` put in?
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type was written
    [[nodiscard]] bool instance(TypeId want, const std::vector<TypeId>& args, TypeId found) const {
        const Type& w = ty(want);
        if (w.kind == TypeKind::Param) {
            return w.len < args.size() && args[w.len] == found;
        }
        const Type& f = ty(found);
        // an array's length is its params[1], a const parameter's Param in `want` (KEEL-125)
        const bool same_len = w.len == f.len || w.kind == TypeKind::Array;
        if (w.kind != f.kind || w.params.size() != f.params.size() || !same_len ||
            w.is_mut != f.is_mut || w.def != f.def || w.int_kind != f.int_kind || w.nat != f.nat) {
            return false;
        }
        for (std::size_t i = 0; i < w.params.size(); ++i) {
            if (!instance(w.params[i], args, f.params[i])) {
                return false;
            }
        }
        return true;
    }
    void payload_fits(const Expr& e, TypeId generic, const std::vector<TypeId>& args,
                      const Expr& part, Mode ctx) {
        // in a contract, any integer is an integer: `Some(a + b)` holds an int (BUG-0042)
        const TypeId wanted = kind(generic) == TypeKind::Param && ty(generic).len < args.size()
                                  ? args[ty(generic).len]
                                  : generic;
        if (instance(generic, args, part.type) || kind(part.type) == TypeKind::Never ||
            opaque(part.type) || // a value of a module not loaded (a single file's check)
            (ctx != Mode::Exec && integer(part.type) && integer(wanted))) {
            return;
        }
        // a value whose own type merely fits (a &mut where a & is wanted) is fine too
        const bool plain = kind(generic) != TypeKind::Param;
        if (plain && fits(generic, part.type, ctx)) {
            return;
        }
        problem(e, "a part typed " + m_->types.name(part.type) + " where the type wants " +
                       m_->types.name(generic));
    }

    void datatype(const Expr& e, Mode ctx) {
        if (e.kind == ExprKind::Field) {
            const Adt* a = adt_of(deref(e.kids[0]->type));
            if (a == nullptr || a->is_enum || e.value >= a->fields.size() ||
                a->fields[e.value].def != e.def) {
                problem(e, "a field of " + m_->types.name(e.kids[0]->type) +
                               " that its struct does not have");
                return;
            }
            fits_in(e.type, e, ctx, "the field");
            const TypeId declared = a->fields[e.value].type;
            const std::vector<TypeId>& args = ty(deref(e.kids[0]->type)).params; // KEEL-027
            if (!fits(e.type, declared, ctx) && !fits(declared, e.type, ctx) &&
                !instance(declared, args, e.type)) {
                problem(e, "a field read as " + m_->types.name(e.type) + " but declared " +
                               m_->types.name(a->fields[e.value].type));
            }
            return;
        }
        const Adt* a = adt_of(e.type);
        if (a == nullptr || a->def != ty(e.type).def) {
            problem(e, "a struct or variant typed " + m_->types.name(e.type));
            return;
        }
        const std::vector<TypeId>& args = ty(e.type).params;
        if (e.kind == ExprKind::StructLit) {
            if (a->is_enum || e.def != a->def || e.kids.size() != a->fields.size()) {
                problem(e, "a struct literal that does not give each field once");
                return;
            }
            for (std::size_t i = 0; i < e.kids.size(); ++i) {
                payload_fits(e, a->fields[i].type, args, *e.kids[i], ctx);
            }
            return;
        }
        if (!a->is_enum || e.value >= a->variants.size() || a->variants[e.value].def != e.def ||
            e.kids.size() != a->variants[e.value].payload.size()) {
            problem(e, "a variant that its enum does not have, or with the wrong payload");
            return;
        }
        for (std::size_t i = 0; i < e.kids.size(); ++i) {
            payload_fits(e, a->variants[e.value].payload[i], args, *e.kids[i], ctx);
        }
    }

    void match(const Expr& e, Mode ctx) {
        if (e.kids.size() != 1) {
            problem(e, "a match without exactly one subject");
            return;
        }
        const TypeId subject = deref(e.kids[0]->type);
        for (const Arm& arm : e.arms) {
            if (arm.pattern == nullptr || arm.body == nullptr) {
                problem(e, "a match arm without a pattern or a body");
                return;
            }
            pattern(e, *arm.pattern, subject);
            if (arm.guard != nullptr) {
                expr(*arm.guard, e.mode == Mode::Exec ? Mode::Exec : higher(ctx, e.mode));
                expect_bool(*arm.guard, "a guard");
            }
            expr(*arm.body, e.mode == Mode::Exec ? Mode::Exec : higher(ctx, e.mode));
            fits_in(e.type, *arm.body, ctx, "an arm");
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    void pattern(const Expr& e, const Pattern& p, TypeId t) {
        if (p.type != t && !opaque(t)) {
            problem(e,
                    "a pattern for " + m_->types.name(p.type) + " matching " + m_->types.name(t));
            return;
        }
        switch (p.kind) {
        case PatternKind::Wildcard:
            return;
        case PatternKind::Binding:
            if (!p.local.valid() || p.local.raw() >= m_->locals.size() ||
                (*m_)[p.local].type != t) {
                problem(e, "a pattern binding a local of another type");
            }
            return;
        case PatternKind::Literal:
        case PatternKind::Range:
            if (!integer(t) && kind(t) != TypeKind::Bool && kind(t) != TypeKind::Str) {
                problem(e, "a literal pattern for " + m_->types.name(t));
            }
            return;
        case PatternKind::Variant:
        case PatternKind::Struct:
            adt_pattern(e, p, t);
            return;
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    void adt_pattern(const Expr& e, const Pattern& p, TypeId t) {
        const Adt* a = adt_of(t);
        const bool variant = p.kind == PatternKind::Variant;
        const bool fits_variant = a != nullptr && variant && p.index < a->variants.size() &&
                                  a->variants[p.index].def == p.def &&
                                  p.kids.size() == a->variants[p.index].payload.size();
        const bool fits_struct = a != nullptr && !variant && p.kids.size() == a->fields.size();
        if (a == nullptr || a->is_enum != variant || (!fits_variant && !fits_struct)) {
            problem(e, "a variant or struct pattern that does not fit " + m_->types.name(t));
            return;
        }
        for (std::size_t i = 0; i < p.kids.size(); ++i) {
            const TypeId generic = variant ? a->variants[p.index].payload[i] : a->fields[i].type;
            if (p.kids[i] == nullptr) {
                problem(e, "a missing sub-pattern");
                return;
            }
            if (!instance(generic, ty(t).params, p.kids[i]->type) && generic != p.kids[i]->type) {
                problem(e, "a sub-pattern typed " + m_->types.name(p.kids[i]->type));
                return;
            }
            pattern(e, *p.kids[i], p.kids[i]->type);
        }
    }

    // forall/exists: a spec bool, with spec binders; a range binder has the range's type.
    void quantifier(const Expr& e) {
        expect_bool(e, "a quantifier");
        if (e.mode != Mode::Spec) {
            problem(e, "a quantifier in " + std::string(mode_name(e.mode)) + " code");
        }
        if (e.kids.size() != 1) {
            problem(e, "a quantifier without exactly one body");
        } else {
            expect_bool(*e.kids[0], "a quantifier's body");
        }
        if (e.binders.empty()) {
            problem(e, "a quantifier binding nothing");
        }
        for (const LocalId b : e.binders) {
            if (!b.valid() || b.raw() >= m_->locals.size()) {
                problem(e, "a quantifier binding an unknown local");
                return;
            }
            if ((*m_)[b].mode != Mode::Spec) {
                problem(e, "a quantifier's binder that is not spec");
            }
        }
        if (e.range != nullptr) {
            const TypeId r = e.range->type;
            if (e.binders.size() != 1 || kind(r) != TypeKind::Range ||
                ty(r).params[0] != (*m_)[e.binders[0]].type) {
                problem(e, "a quantifier over " + m_->types.name(r) + " binding " +
                               std::to_string(e.binders.size()) + " locals");
            }
        }
    }

    // A var, an element of one, or what a `&mut` points at (keel-control(7) ASSIGNMENT).
    // keel-trusted(7): `&x as *T`, `&mut x as *mut T`, `*mut T` to `*T`, a pointer to `usize`
    // and a `usize` to a pointer.
    [[nodiscard]] bool pointer_cast(TypeId from, TypeId to) const {
        const auto usize = [&](TypeId t) {
            return kind(t) == TypeKind::Int && ty(t).int_kind == hir::IntKind::Usize;
        };
        if (kind(to) == TypeKind::Ptr) {
            const bool same = (kind(from) == TypeKind::Ref || kind(from) == TypeKind::Ptr) &&
                              ty(from).params[0] == ty(to).params[0];
            return (same && (ty(from).is_mut || !ty(to).is_mut)) || usize(from);
        }
        return kind(from) == TypeKind::Ptr && usize(to);
    }

    void asm_rule(const Expr& e) {
        std::size_t values = 0;
        for (const AsmOperand& op : e.asm_ops) {
            values += op.dir == ast::AsmDir::Clobber ? 0 : 1;
        }
        if (e.mode != Mode::Exec || kind(e.type) != TypeKind::Unit || values != e.kids.size()) {
            problem(e, "an asm that is not an exec () with one value for each operand");
            return;
        }
        std::size_t k = 0;
        for (const AsmOperand& op : e.asm_ops) {
            if (op.dir == ast::AsmDir::Clobber) {
                continue;
            }
            const Expr& v = *e.kids[k++];
            if (op.dir != ast::AsmDir::In && !assignable(v)) {
                problem(v, "an asm output that cannot be assigned");
            }
        }
    }

    [[nodiscard]] bool assignable(const Expr& place) const {
        if (place.kind == ExprKind::Local) {
            return (*m_)[place.local].is_mut;
        }
        if (place.kind == ExprKind::Unary && place.unop == ast::UnOp::Deref) {
            const TypeId p = place.kids[0]->type;
            return (kind(p) == TypeKind::Ref || kind(p) == TypeKind::Ptr) && ty(p).is_mut;
        }
        if (place.kind == ExprKind::Field) { // a field of a var, or of what a `&mut` reaches
            const Expr& base = *place.kids[0];
            if (kind(base.type) == TypeKind::Ref) {
                return ty(base.type).is_mut;
            }
            return assignable(base);
        }
        if (place.kind != ExprKind::Index || kind(place.kids[1]->type) == TypeKind::Range) {
            return false;
        }
        const Expr& base = *place.kids[0];
        if (kind(base.type) == TypeKind::Ref) {
            return ty(base.type).is_mut && kind(ty(base.type).params[0]) != TypeKind::Str;
        }
        return kind(base.type) == TypeKind::Array && assignable(base);
    }
    // (assignable recurses through fields and elements: as deep as the place was written)

    // Through any references: what an array or slice is made of, if e's type is one (KEEL-024).
    [[nodiscard]] std::optional<TypeId> element(TypeId t) const {
        while (kind(t) == TypeKind::Ref) {
            t = ty(t).params[0];
        }
        if (kind(t) == TypeKind::Array || kind(t) == TypeKind::Slice) {
            return ty(t).params[0];
        }
        if (kind(t) == TypeKind::Str) {
            return m_->types.byte();
        }
        return std::nullopt;
    }

    void sequence(const Expr& e, Mode ctx) {
        const TypeKind base = e.kids.empty() ? TypeKind::Error : collection(e.kids[0]->type);
        if (e.kind == ExprKind::Len &&
            (base == TypeKind::Seq || base == TypeKind::Set || base == TypeKind::Map)) {
            if (ctx == Mode::Exec || kind(e.type) != TypeKind::MathInt) {
                problem(e, "`.len` of " + m_->types.name(e.kids[0]->type) + " typed " +
                               m_->types.name(e.type));
            }
            return;
        }
        if (e.kind == ExprKind::Index && (base == TypeKind::Seq || base == TypeKind::Map)) {
            spec_index(e, ctx);
            return;
        }
        if (e.kind == ExprKind::Len) {
            if (!element(e.kids[0]->type) && !opaque(e.kids[0]->type)) {
                problem(e, "`.len` of " + m_->types.name(e.kids[0]->type));
            }
            if (kind(e.type) != TypeKind::Int || ty(e.type).int_kind != IntKind::Usize) {
                problem(e, "`.len` typed " + m_->types.name(e.type));
            }
            return;
        }
        if (e.kind == ExprKind::Index) {
            indexing(e, ctx);
            return;
        }
        if (kind(e.type) != TypeKind::Array) {
            problem(e, "an array literal typed " + m_->types.name(e.type));
            return;
        }
        const Type& a = ty(e.type);
        if (e.kind == ExprKind::Array && a.len != e.kids.size()) {
            problem(e, "an array of " + std::to_string(e.kids.size()) + " elements typed " +
                           m_->types.name(e.type));
        }
        if (e.kind == ExprKind::Repeat && a.len != e.value) {
            problem(e,
                    "a repeat of " + std::to_string(e.value) + " typed " + m_->types.name(e.type));
        }
        for (const Expr* k : e.kids) {
            fits_in(a.params[0], *k, ctx, "an element");
        }
    }

    // s[i], s[a..b] of a seq (integer indices); m[k] of a map: in specs only.
    void spec_index(const Expr& e, Mode ctx) {
        const Type& c = ty(stripped(e.kids[0]->type));
        if (ctx == Mode::Exec) {
            problem(e, "indexing " + m_->types.name(e.kids[0]->type) + " in compiled code");
        }
        if (c.kind == TypeKind::Map) {
            if (e.type != c.params[1]) {
                problem(e, "a map value typed " + m_->types.name(e.type));
            }
            return;
        }
        const bool sliced = kind(e.kids[1]->type) == TypeKind::Range;
        const bool ok = sliced
                            ? kind(e.type) == TypeKind::Seq && ty(e.type).params[0] == c.params[0]
                            : e.type == c.params[0];
        if (!ok) {
            problem(e, "a seq element typed " + m_->types.name(e.type));
        }
    }

    // a[i]: an element, with a usize (any integer in specs); a[lo..hi]: a slice.
    void indexing(const Expr& e, Mode ctx) {
        const auto elem = element(e.kids[0]->type);
        const TypeId index = e.kids[1]->type;
        if (!elem) {
            if (!opaque(e.kids[0]->type)) {
                problem(e, "indexing " + m_->types.name(e.kids[0]->type));
            }
            return;
        }
        const bool sliced = kind(index) == TypeKind::Range;
        const bool usize = kind(index) == TypeKind::Int && ty(index).int_kind == IntKind::Usize;
        if (!sliced && !usize && (ctx == Mode::Exec || !integer(index))) {
            problem(e, "an index of type " + m_->types.name(index));
        }
        if (!sliced && e.type != *elem) {
            problem(e, "an element typed " + m_->types.name(e.type) + ", not " +
                           m_->types.name(*elem));
        }
        TypeId base = e.kids[0]->type;
        while (kind(base) == TypeKind::Ref) {
            base = ty(base).params[0];
        }
        if (sliced && kind(base) == TypeKind::Str) { // a str's slice is a str (KEEL-093)
            if (kind(e.type) != TypeKind::Str) {
                problem(e, "a str slice typed " + m_->types.name(e.type));
            }
            return;
        }
        if (sliced && (kind(e.type) != TypeKind::Slice || ty(e.type).params[0] != *elem)) {
            problem(e, "a slice typed " + m_->types.name(e.type));
        }
    }

    // An if's branches and a block's value agree with its type.
    void branches(const Expr& e, Mode ctx) {
        if (e.kind == ExprKind::Block) {
            if (!e.kids.empty()) {
                fits_in(e.type, *e.kids[0], ctx, "a block's value");
            } else if (kind(e.type) != TypeKind::Unit && kind(e.type) != TypeKind::Never) {
                problem(e, "a block without a value typed " + m_->types.name(e.type));
            }
            return;
        }
        expect_bool(*e.kids[0], "a condition");
        if (e.kids.size() == 3) {
            fits_in(e.type, *e.kids[1], ctx, "a branch");
            fits_in(e.type, *e.kids[2], ctx, "a branch");
        } else if (kind(e.type) != TypeKind::Unit) {
            problem(e, "an if without else typed " + m_->types.name(e.type));
        }
    }

    void unary(const Expr& e) {
        const TypeId x = e.kids[0]->type;
        if (e.unop == ast::UnOp::Neg && (!integer(x) || !fits(e.type, x, Mode::Spec))) {
            problem(e, "a negation of " + m_->types.name(x));
        } else if (e.unop == ast::UnOp::Not && kind(x) != TypeKind::Bool && !integer(x)) {
            problem(e, "`!` of " + m_->types.name(x));
        } else if ((e.unop == ast::UnOp::Ref || e.unop == ast::UnOp::RefMut) &&
                   (kind(e.type) != TypeKind::Ref || ty(e.type).params[0] != x ||
                    ty(e.type).is_mut != (e.unop == ast::UnOp::RefMut))) {
            problem(e, "a reference typed " + m_->types.name(e.type) + " to " + m_->types.name(x));
        } else if (e.unop == ast::UnOp::Deref &&
                   ((kind(x) != TypeKind::Ref && kind(x) != TypeKind::Ptr) ||
                    ty(x).params[0] != e.type) &&
                   !opaque(x)) {
            problem(e, "`*` of " + m_->types.name(x) + " typed " + m_->types.name(e.type));
        }
    }

    void binary(const Expr& e, Mode ctx) {
        const TypeId l = e.kids[0]->type;
        const TypeId r = e.kids[1]->type;
        if (is_logic(e.binop)) {
            expect_bool(*e.kids[0], "an operand of a logic operator");
            expect_bool(*e.kids[1], "an operand of a logic operator");
            expect_bool(e, "a logic operator");
            return;
        }
        if (is_compare(e.binop)) {
            expect_bool(e, "a comparison");
            if (!fits(l, r, ctx) && !fits(r, l, ctx)) {
                problem(e, "a comparison of " + m_->types.name(l) + " with " + m_->types.name(r));
            }
            return;
        }
        if (e.binop == BinOp::Range || e.binop == BinOp::RangeIncl) {
            if (!integer(l) || !fits(l, r, ctx) || kind(e.type) != TypeKind::Range ||
                !fits(ty(e.type).params[0], l, ctx)) {
                problem(e, "a range of " + m_->types.name(l) + " and " + m_->types.name(r) +
                               " typed " + m_->types.name(e.type));
            }
            return;
        }
        if (is_shift(e.binop)) {
            if (!integer(l) || !integer(r) || !fits(e.type, l, ctx)) {
                problem(e, "a shift of " + m_->types.name(l) + " by " + m_->types.name(r));
            }
            return;
        }
        if (e.binop == ast::BinOp::Add && kind(l) == TypeKind::Ptr && e.type == l && integer(r)) {
            return; // `p.add(n)`: n elements on (keel-trusted(7))
        }
        if (!integer(l) || !integer(r) || !fits(l, r, ctx) || !fits(e.type, l, ctx)) {
            problem(e, "arithmetic on " + m_->types.name(l) + " and " + m_->types.name(r) +
                           " typed " + m_->types.name(e.type));
        }
    }

    void call(const Expr& e, Mode ctx) {
        const Type& f = ty(e.kids[0]->type);
        if (f.kind == TypeKind::Opaque) {
            return; // an import or a generic: KEEL-025, KEEL-029
        }
        if (f.kind != TypeKind::Fn) {
            problem(e, "a call of " + m_->types.name(e.kids[0]->type));
            return;
        }
        if (f.params.size() + 1 != e.kids.size()) {
            problem(e, "a call with the wrong number of arguments");
            return;
        }
        for (std::size_t i = 0; i < f.params.size(); ++i) {
            fits_in(f.params[i], *e.kids[i + 1], ctx, "an argument");
        }
        if (!fits(e.type, f.ret, ctx)) {
            problem(e, "a call typed " + m_->types.name(e.type) + " that returns " +
                           m_->types.name(f.ret));
        }
    }

    // ---- Statements

    void stmt(const Stmt& s, Mode ctx) {
        switch (s.kind) {
        case StmtKind::Let: {
            const Local& l = (*m_)[s.local];
            const Mode m = higher(ctx, l.mode);
            expr(*s.value, m);
            fits_in(l.type, *s.value, m, "a let's value");
            return;
        }
        case StmtKind::Assign:
            expr(*s.place, ctx);
            expr(*s.value, ctx);
            if (!assignable(*s.place)) {
                problem(*s.place, "an assignment to something that is not a var");
            }
            fits_in(s.place->type, *s.value, ctx, "an assigned value");
            return;
        case StmtKind::Expr:
            if (s.mode != Mode::Exec && s.value->kind != ExprKind::Call) {
                problem(*s.value, "a ghost statement that is not a call");
            }
            expr(*s.value, higher(ctx, s.mode));
            return;
        case StmtKind::Return:
            if (s.value != nullptr) {
                expr(*s.value, ctx);
                if (fn_ != nullptr) {
                    fits_in(fn_->ret, *s.value, ctx, "a returned value");
                }
            }
            return;
        case StmtKind::Assert:
            expr(*s.value, Mode::Spec);
            expect_bool(*s.value, "an assertion");
            return;
        case StmtKind::Assume:
            expr(*s.value, Mode::Spec);
            expect_bool(*s.value, "an assumption");
            return;
        case StmtKind::While:
            expr(*s.value, ctx);
            expect_bool(*s.value, "a loop condition");
            for (const Expr* inv : s.invariants) {
                expr(*inv, Mode::Spec);
                expect_bool(*inv, "an invariant");
            }
            if (s.decreases != nullptr) {
                expr(*s.decreases, Mode::Spec);
            }
            expr(*s.body, ctx);
            if (s.step != nullptr) {
                stmt(*s.step, ctx);
            }
            return;
        case StmtKind::Drop: // drop elaboration's (KEEL-073)
            expr(*s.place, Mode::Exec);
            if (!droppable_place(*s.place)) {
                problem(*s.place,
                        "a drop of something that is not a local, a field, `*r` or `a[k]`");
            }
            if (s.local.valid() && (s.local.raw() >= m_->locals.size() ||
                                    kind((*m_)[s.local].type) != TypeKind::Bool)) {
                problem(*s.place, "a drop whose flag is not a bool local");
            }
            return;
        case StmtKind::Break:
        case StmtKind::Continue:
        case StmtKind::Opaque:
            return;
        }
    }

    // What a drop may drop: a local, a field of a place, or what a `&mut` points at.
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool droppable_place(const Expr& p) const {
        if (p.kind == ExprKind::Local) {
            return true;
        }
        if (p.kind == ExprKind::Field) {
            return droppable_place(*p.kids[0]);
        }
        if (p.kind == ExprKind::Index) { // an element, at an index computed once
            return p.kids[1]->kind == ExprKind::Local && kind(p.kids[1]->type) != TypeKind::Range &&
                   droppable_place(*p.kids[0]);
        }
        return p.kind == ExprKind::Unary && p.unop == ast::UnOp::Deref &&
               kind(p.kids[0]->type) == TypeKind::Ref && ty(p.kids[0]->type).is_mut;
    }

    const Module* m_;
    std::size_t* opaque_;
    const Function* fn_ = nullptr;
    std::string where_;
    std::vector<std::string> problems_;
};

// ---- Dump

class Dumper {
  public:
    Dumper(const Module& m, const Interner& names) : m_(&m), names_(&names) {}

    std::string run() {
        std::vector<std::pair<std::string, const Predicate*>> predicates; // sorted: a stable dump
        for (const auto& [def, a] : m_->adts) {
            if (a.invariant.body != nullptr) {
                predicates.emplace_back("struct " + std::string(names_->str(a.name)) + " invariant",
                                        &a.invariant);
            }
        }
        for (const auto& [def, p] : m_->refinements) {
            predicates.emplace_back("where of " + m_->types.name((*m_)[p.self].type) + " #" +
                                        std::to_string(def.raw()),
                                    &p);
        }
        std::sort(predicates.begin(), predicates.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [title, p] : predicates) {
            out_ += title + " (" + local(p->self) + ")\n";
            expr(*p->body, 1);
        }
        for (const Function& f : m_->functions) {
            out_ += std::string(mode_name(f.mode)) + " fn " + function_name(f) + "(";
            for (std::size_t i = 0; i < f.params.size(); ++i) {
                out_ += (i == 0 ? "" : ", ") + local(f.params[i]) + ": " +
                        m_->types.name((*m_)[f.params[i]].type);
            }
            out_ += ") -> " + m_->types.name(f.ret) + "\n";
            for (const Expr* c : f.requires_) {
                line(1, "requires");
                expr(*c, 2);
            }
            for (const Expr* c : f.ensures) {
                line(1, "ensures");
                expr(*c, 2);
            }
            for (const Expr* c : f.decreases) {
                line(1, "decreases");
                expr(*c, 2);
            }
            if (f.body != nullptr) {
                line(1, "body");
                expr(*f.body, 2);
            }
        }
        for (const Const& c : m_->consts) {
            // `const _ = assert(c)` has no name (BUG-0083)
            const std::string name = c.name.valid() ? std::string(names_->str(c.name)) : "_";
            out_ += "const " + name + ": " + m_->types.name(c.type) + "\n";
            expr(*c.value, 1);
        }
        return std::move(out_);
    }

  private:
    // A test block has no name but its string: `test "name"` (BUG-0083: it was read as a name).
    [[nodiscard]] std::string function_name(const Function& f) const {
        if (f.is_test()) {
            return "test " + std::string(names_->str(f.test_name));
        }
        return f.name.valid() ? std::string(names_->str(f.name)) : std::string("_");
    }

    void line(std::size_t depth, const std::string& text) {
        out_.append(2 * depth, ' ');
        out_ += text + "\n";
    }
    [[nodiscard]] std::string local(LocalId id) const {
        const Local& l = (*m_)[id];
        return (l.name.valid() ? std::string(names_->str(l.name)) : "%t") + "#" +
               std::to_string(id.raw());
    }

    void expr(const Expr& e, std::size_t depth) {
        // one per ExprKind, in its order: `asm` was missing, and dumping one threw (BUG-0082)
        static constexpr std::array<std::string_view, 27> kKinds = {
            "int",   "bool",   "str",    "local",   "item",  "unary", "binary", "cast", "call",
            "if",    "block",  "result", "old",     "index", "array", "repeat", "len",  "builtin",
            "quant", "struct", "field",  "variant", "match", "spec",  "opaque", "temp", "asm"};
        static_assert(kKinds.size() == static_cast<std::size_t>(ExprKind::Asm) + 1);
        std::string text = std::string(kKinds.at(static_cast<std::size_t>(e.kind))) + label(e);
        text += " : " + m_->types.name(e.type);
        if (e.mode != Mode::Exec) {
            text += " [" + std::string(mode_name(e.mode)) + "]";
        }
        line(depth, text);
        for (const Stmt* s : e.stmts) {
            stmt(*s, depth + 1);
        }
        if (e.range != nullptr) {
            line(depth + 1, "in");
            expr(*e.range, depth + 2);
        }
        if (e.trigger != nullptr) {
            line(depth + 1, "trigger");
            expr(*e.trigger, depth + 2);
        }
        for (const Expr* k : e.kids) {
            expr(*k, depth + 1);
        }
        for (const Arm& arm : e.arms) {
            line(depth + 1, "arm " + pattern(*arm.pattern));
            if (arm.guard != nullptr) {
                line(depth + 2, "if");
                expr(*arm.guard, depth + 3);
            }
            expr(*arm.body, depth + 2);
        }
    }

    // What follows an expression's kind in the dump: its value, name or operator.
    [[nodiscard]] std::string label(const Expr& e) const {
        std::string out;
        if (e.kind == ExprKind::Int) {
            out += std::string(" ") + (e.negative ? "-" : "") + std::to_string(e.value);
        } else if (e.kind == ExprKind::Bool) {
            out += e.value != 0 ? " true" : " false";
        } else if (e.kind == ExprKind::Str) {
            out += " " + std::string(names_->str(e.text));
        } else if (e.kind == ExprKind::Local || e.kind == ExprKind::Temp) {
            out += " " + local(e.local);
        } else if (e.kind == ExprKind::Builtin) {
            out += " std.io." + std::string(names_->str(e.text));
        } else if (e.kind == ExprKind::SpecOp) {
            out += " " + std::string(spec_op_name(static_cast<SpecOp>(e.value)));
        } else if (e.kind == ExprKind::Item) {
            out += " " + (e.text.valid() ? std::string(names_->str(e.text))
                                         : "def" + std::to_string(e.def.raw()));
        } else if (e.kind == ExprKind::Unary) {
            out += " " + std::string(ast::spelling(e.unop));
        } else if (e.kind == ExprKind::Binary) {
            out += " " + std::string(ast::spelling(e.binop));
        } else if (e.kind == ExprKind::StructLit || e.kind == ExprKind::Variant ||
                   e.kind == ExprKind::Field) {
            out += " " + (e.text.valid() ? std::string(names_->str(e.text))
                                         : "#" + std::to_string(e.value));
        } else if (e.kind == ExprKind::Quant) {
            out += e.is_forall ? " forall" : " exists";
            for (const LocalId b : e.binders) {
                out += " " + local(b) + ": " + m_->types.name((*m_)[b].type);
            }
        }
        return out;
    }

    [[nodiscard]] static std::string number(std::uint64_t v, bool negative) {
        return (negative ? "-" : "") + std::to_string(v);
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    [[nodiscard]] std::string pattern(const Pattern& p) const {
        switch (p.kind) {
        case PatternKind::Wildcard:
            return "_";
        case PatternKind::Binding:
            return local(p.local);
        case PatternKind::Literal:
            if (kind_of(p.type) == TypeKind::Bool) {
                return p.value != 0 ? "true" : "false";
            }
            return number(p.value, p.negative);
        case PatternKind::Range:
            return number(p.value, p.negative) + (p.inclusive ? "..=" : "..") +
                   number(p.hi, p.hi_negative);
        case PatternKind::Variant:
        case PatternKind::Struct: {
            std::string out = p.kind == PatternKind::Variant ? "variant#" : "struct";
            if (p.kind == PatternKind::Variant) {
                out += std::to_string(p.index);
            }
            out += "(";
            for (std::size_t i = 0; i < p.kids.size(); ++i) {
                out += (i == 0 ? "" : ", ") + pattern(*p.kids[i]);
            }
            return out + ")";
        }
        }
        return "?";
    }
    [[nodiscard]] TypeKind kind_of(TypeId t) const { return m_->types[t].kind; }

    void stmt(const Stmt& s, std::size_t depth) {
        switch (s.kind) {
        case StmtKind::Let: {
            const Local& l = (*m_)[s.local];
            std::string keyword = l.is_mut ? "var " : "let ";
            if (l.mode == Mode::Ghost) {
                keyword = "ghost let ";
            }
            line(depth, keyword + local(s.local) + ": " + m_->types.name(l.type));
            expr(*s.value, depth + 1);
            return;
        }
        case StmtKind::Assign:
            if (s.place->kind == ExprKind::Local) {
                line(depth, "assign " + local(s.place->local));
            } else {
                line(depth, "assign");
                expr(*s.place, depth + 1);
            }
            expr(*s.value, depth + 1);
            return;
        case StmtKind::Expr:
            line(depth, s.mode == Mode::Ghost ? "ghost expr" : "expr");
            expr(*s.value, depth + 1);
            return;
        case StmtKind::Return:
            line(depth, "return");
            if (s.value != nullptr) {
                expr(*s.value, depth + 1);
            }
            return;
        case StmtKind::Assert:
            line(depth, "assert");
            expr(*s.value, depth + 1);
            return;
        case StmtKind::Assume:
            line(depth, "assume");
            expr(*s.value, depth + 1);
            return;
        case StmtKind::While:
            line(depth, "while");
            expr(*s.value, depth + 1);
            for (const Expr* inv : s.invariants) {
                line(depth + 1, "invariant");
                expr(*inv, depth + 2);
            }
            if (s.decreases != nullptr) {
                line(depth + 1, "decreases");
                expr(*s.decreases, depth + 2);
            }
            expr(*s.body, depth + 1);
            if (s.step != nullptr) {
                line(depth + 1, "step");
                stmt(*s.step, depth + 2);
            }
            return;
        case StmtKind::Break:
            line(depth, "break");
            return;
        case StmtKind::Continue:
            line(depth, "continue");
            return;
        case StmtKind::Drop:
            line(depth, s.local.valid() ? "drop if " + local(s.local) : std::string("drop"));
            expr(*s.place, depth + 1);
            return;
        case StmtKind::Opaque:
            line(depth, "opaque statement");
            return;
        }
    }

    const Module* m_;
    const Interner* names_;
    std::string out_;
};
// NOLINTEND(misc-no-recursion)

} // namespace

std::vector<std::string> validate(const Module& module, std::size_t* opaque) {
    return Validator(module, opaque).run();
}

std::string dump(const Module& module, const Interner& names) {
    return Dumper(module, names).run();
}

} // namespace keel::hir
