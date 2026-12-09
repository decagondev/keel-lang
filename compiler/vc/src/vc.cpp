// Includes its own public header first, which proves the header is self-contained.
#include "keel/vc.h"

#include "keel/ast.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Verification conditions (docs/architecture/07-verification.md), by forward symbolic execution:
//
//  - Values are passified. Every let, assignment, join and call result is a fresh logic variable
//    (`x@1`) defined by an equality. A fresh definition constrains nothing else, so definitions
//    and type ranges are *facts* shared by every obligation of the function, and formulas stay
//    linear in the size of the code.
//  - A State carries the path: the branch conditions taken, and every fact assumed on the way
//    (requires, callee ensures, goals already proven).
//  - check() makes an obligation `facts + path => goal`, then assumes the goal on the path: what is
//    proven once may be relied on afterwards (assert, then assume).
//  - A value the prover cannot represent (a str, a construct a later wave proves) is null. A goal
//    that needs one becomes an Unsupported obligation (V0011): never skipped.
//  - An array or slice is an Int *handle* h, read through `%len(h)` and `%at(h, i)` (`%atb` for
//    bool elements). Its type's facts (length, element ranges) come with each fresh handle, and
//    every new value (a literal, a slicing, `a[i] = v`) is a fresh handle defined from the old
//    ones: arrays are values. References are read through: `&a` is a's handle (KEEL-037).
//  - A struct or enum value is an Int handle too (KEEL-040): a struct's fields are functions of
//    it (`%Ring.head(h)`), an enum's variant number and payloads too (`%Option<u32>.tag(h)`,
//    `%Option<u32>.Some.0(h)`). A literal, a variant and a field write are fresh handles defined
//    by their fields; equality is field by field (never the handles'), so a handle's identity
//    means nothing. Invariants and refinements are proven where values flow in, assumed where
//    they come from (keel-contracts(7) VERIFICATION).

namespace keel::vc {

namespace {

using logic::Int128;
using logic::Sort;
using logic::Term;

constexpr Int128 pow2(unsigned n) {
    return static_cast<Int128>(1) << n;
}

// What a reference local borrows, when the prover knows exactly (KEEL-042): a place of a local
// (its fields and indexes, through a `&mut` parameter's deref), each index as it was at the borrow.
struct Target {
    const hir::Expr* place = nullptr;
    std::map<const hir::Expr*, Term> keys;
    bool operator==(const Target&) const = default;
};

struct State {
    std::map<hir::LocalId, Term> env;       // each local's current value (null: not representable)
    std::vector<Term> path;                 // what is known on this path
    bool done = false;                      // returned: nothing after this runs
    std::map<hir::LocalId, Target> targets; // reference locals that borrow a known place
};

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): holds references for one function
class FunctionVc {
  public:
    FunctionVc(const hir::Module& m, const Interner& names, logic::Logic& l,
               const std::map<DefId, const hir::Function*>& fns,
               const std::map<DefId, const hir::Const*>& consts, std::vector<Obligation>& out)
        : m_(&m), names_(&names), l_(&l), fns_(&fns), consts_(&consts), out_(&out),
          utf8_(str_spec("utf8", 1)), is_boundary_(str_spec("is_boundary", 2)) {}

    void run(const hir::Function& f) {
        fn_ = &f;
        bv_ = f.bitvector; // keel-proving(7) BIT-VECTOR PROOFS (KEEL-088)
        int_ivals_.clear();
        fn_name_ = f.is_test()
                       ? std::string("test") // its string is no name for logic or files
                       : (f.name.valid() ? std::string(names_->str(f.name)) : "") + f.instance;
        State st;
        for (const hir::LocalId p : f.params) {
            const std::string name = local_name(p); // `self` has no name symbol
            st.env[p] = fresh(name.empty() ? "self" : name, (*m_)[p].type, /*versioned=*/false);
        }
        for (const hir::LocalId p : f.params) { // what each parameter's type promises (KEEL-040)
            assume_value(st, (*m_)[p].type, (*m_)[p].refinement, st.env[p]);
        }
        entry_ = st.env;
        entry_measure_.clear();
        fuel_.clear();
        points_.clear();
        points_into(f.body);
        exposed_.clear();
        exposed(f.body);
        for (const hir::LocalId p : f.params) {
            if (mut_param(p)) {
                exposed_.insert(p); // what it points at, a pointer may reach too
            }
        }
        for (const auto& [def, n] : f.reveals) { // keel-spec(7): for the whole function
            fuel_[def] = std::max(fuel_[def], n);
        }
        imported_laws(f);
        trait_laws(f);
        for (const hir::Expr* d : f.decreases) {
            State at_entry = st;
            entry_measure_.push_back(expr(*d, at_entry)); // spec: proves nothing, needs nothing
        }
        for (const hir::Expr* r : f.requires_) {
            if (const Term g = expr(*r, st); g != nullptr) {
                st.path.push_back(g);
            }
        }
        if (f.body == nullptr) {
            if (f.is_law) {
                postconditions(st, nullptr, f.span); // a law with no `by` block: just its rule
            }
            return;
        }
        const Term v = expr(*f.body, st);
        if (!st.done) {
            postconditions(st, v, f.body->span);
        }
    }

  private:
    // ---- Types and values

    // A type as the prover sees it: a Vec<T> is a seq<T>, a Box<T> its T (KEEL-074).
    [[nodiscard]] const hir::Type& ty(hir::TypeId t) const { return m_->types[model(t)]; }
    [[nodiscard]] hir::TypeId model(hir::TypeId t) const {
        for (auto it = m_->models.find(t); it != m_->models.end(); it = m_->models.find(t)) {
            t = it->second;
        }
        return t;
    }

    // NOLINTNEXTLINE(misc-no-recursion): an element's sort
    [[nodiscard]] std::optional<Sort> sort_of(hir::TypeId t) const {
        const hir::TypeKind k = ty(t).kind;
        if (k == hir::TypeKind::Int || k == hir::TypeKind::MathInt) {
            return bv_ ? Sort::Bv : Sort::Int;
        }
        if (k == hir::TypeKind::Bool) {
            return Sort::Bool;
        }
        if (k == hir::TypeKind::Ptr || k == hir::TypeKind::Str) {
            return Sort::Int; // an opaque address (keel-trusted(7)); a str's handle (KEEL-093)
        }
        if (k == hir::TypeKind::Ref) {
            return sort_of(ty(t).params[0]); // read through
        }
        if (k == hir::TypeKind::Array || k == hir::TypeKind::Slice || k == hir::TypeKind::Seq ||
            k == hir::TypeKind::Set) {
            return sort_of(ty(t).params[0]) ? std::optional(Sort::Int) : std::nullopt; // a handle
        }
        if (k == hir::TypeKind::Map) {
            return sort_of(ty(t).params[0]) && sort_of(ty(t).params[1]) ? std::optional(Sort::Int)
                                                                        : std::nullopt;
        }
        if (k == hir::TypeKind::Adt && m_->adts.contains(ty(t).def)) {
            return Sort::Int; // a handle (KEEL-040)
        }
        return std::nullopt;
    }

    // ---- Structs and enums (KEEL-040)

    [[nodiscard]] hir::TypeId deref(hir::TypeId t) const {
        while (ty(t).kind == hir::TypeKind::Ref) {
            t = ty(t).params[0];
        }
        return t;
    }
    // The struct or enum `t` is, through references.
    [[nodiscard]] const hir::Adt* adt_of(hir::TypeId t) const {
        t = deref(t);
        if (ty(t).kind != hir::TypeKind::Adt) {
            return nullptr;
        }
        const auto it = m_->adts.find(ty(t).def);
        return it == m_->adts.end() ? nullptr : &it->second;
    }
    // The prefix of its functions: `%Ring`, `%Option<u32>` (an instance: payload sorts differ).
    [[nodiscard]] std::string prefix(hir::TypeId t) const {
        return "%" + qualified(adt_of(t) != nullptr ? adt_of(t)->module : 0) +
               m_->types.name(deref(t));
    }
    // `geom.` for an item of module geom, nothing for the root's (KEEL-025): two modules may
    // each define a `double` or a `Point`, and the logic must not confuse them.
    [[nodiscard]] std::string qualified(std::uint32_t module) const {
        return module < m_->modules.size() && !m_->modules[module].empty()
                   ? m_->modules[module] + "."
                   : std::string();
    }
    // A payload's type in the instance `t` (a Param stands for one of t's type arguments).
    [[nodiscard]] hir::TypeId payload_type(hir::TypeId t, std::size_t k, std::size_t j) const {
        t = deref(t);
        return m_->types.substituted(adt_of(t)->variants[k].payload[j], ty(t).params);
    }
    // A field's type in the instance `t` (KEEL-027), as payload_type does for a payload.
    [[nodiscard]] hir::TypeId field_type(hir::TypeId t, std::size_t i) const {
        t = deref(t);
        return m_->types.substituted(adt_of(t)->fields[i].type, ty(t).params);
    }
    // Field i of struct value h, or null when the field's type is not representable.
    Term field_of(hir::TypeId t, std::size_t i, Term h) {
        const hir::AdtField& f = adt_of(t)->fields[i];
        const auto s = sort_of(field_type(t, i));
        if (h == nullptr || !s) {
            return nullptr;
        }
        return l_->app(prefix(t) + "." + std::string(names_->str(f.name)), {h}, *s);
    }
    Term tag_of(hir::TypeId t, Term h) {
        return h == nullptr ? nullptr : l_->app(prefix(t) + ".tag", {h}, Sort::Int);
    }
    // Payload j of variant k of enum value h (meaningful when h is that variant).
    Term payload_of(hir::TypeId t, std::size_t k, std::size_t j, Term h) {
        const auto s = sort_of(payload_type(t, k, j));
        if (h == nullptr || !s) {
            return nullptr;
        }
        return l_->app(prefix(t) + "." + std::string(names_->str(adt_of(t)->variants[k].name)) +
                           "." + std::to_string(j),
                       {h}, *s);
    }

    // A struct's fields' facts, or an enum's: its variant number, and every payload's facts (true
    // or not of the variant it is: a payload of another variant is a value nobody reads).
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type, which never contains itself
    Term adt_range(hir::TypeId t, Term h) {
        const hir::Adt& a = *adt_of(t);
        std::vector<Term> parts;
        if (a.is_enum) {
            enum_range(t, h, parts);
        }
        for (std::size_t i = 0; i < a.fields.size(); ++i) { // an enum has no fields
            if (const Term f = field_of(t, i, h); f != nullptr) {
                if (const Term rf = range(field_type(t, i), f); rf != nullptr) {
                    parts.push_back(rf);
                }
            }
        }
        return parts.empty() ? nullptr : l_->all(parts);
    }
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    void enum_range(hir::TypeId t, Term h, std::vector<Term>& parts) {
        const hir::Adt& a = *adt_of(t);
        {
            const Term tag = tag_of(t, h);
            parts.push_back(l_->le(l_->lit(0), tag));
            parts.push_back(l_->lt(tag, l_->lit(static_cast<Int128>(a.variants.size()))));
            for (std::size_t k = 0; k < a.variants.size(); ++k) {
                for (std::size_t j = 0; j < a.variants[k].payload.size(); ++j) {
                    if (const Term p = payload_of(t, k, j, h); p != nullptr) {
                        if (const Term rp = range(payload_type(t, k, j), p); rp != nullptr) {
                            parts.push_back(rp);
                        }
                    }
                }
            }
        }
    }

    // a == b for values of type t: structs field by field, enums by variant and payload; null
    // when a part cannot be compared.
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    Term equal(hir::TypeId t, Term a, Term b) {
        if (a == nullptr || b == nullptr) {
            return nullptr;
        }
        if (const Term c = collection_equal(t, a, b); c != nullptr) {
            return c; // KEEL-096
        }
        const hir::Adt* adt = adt_of(t);
        if (adt == nullptr) {
            return a->sort == b->sort ? l_->eq(a, b) : nullptr;
        }
        std::vector<Term> parts;
        if (!adt->is_enum) {
            for (std::size_t i = 0; i < adt->fields.size(); ++i) {
                const Term e = equal(field_type(t, i), field_of(t, i, a), field_of(t, i, b));
                if (e == nullptr) {
                    return nullptr;
                }
                parts.push_back(e);
            }
            const Term fields = l_->all(parts);
            same_handle(fields, a, b);
            return fields;
        }
        const Term tag = tag_of(t, a);
        parts.push_back(l_->eq(tag, tag_of(t, b)));
        for (std::size_t k = 0; k < adt->variants.size(); ++k) {
            std::vector<Term> same;
            for (std::size_t j = 0; j < adt->variants[k].payload.size(); ++j) {
                const Term e =
                    equal(payload_type(t, k, j), payload_of(t, k, j, a), payload_of(t, k, j, b));
                if (e == nullptr) {
                    return nullptr;
                }
                same.push_back(e);
            }
            if (!same.empty()) {
                parts.push_back(
                    l_->implies(l_->eq(tag, l_->lit(static_cast<Int128>(k))), l_->all(same)));
            }
        }
        return l_->all(parts);
    }

    // Two struct values with equal fields are one value: for this pair, wherever it is compared,
    // `fields equal ==> a == b`, so what is said of one is said of the other (BUG-0046: a frame
    // `b[k] == a[k]` then carries `le(b[k], x)` to `le(a[k], x)`). Only the pairs a proof compares
    // get it, under the enclosing quantifiers' binders it mentions: one fact for every handle
    // would leave the solver no model to find where a counterexample is wanted.
    void same_handle(Term fields, Term a, Term b) {
        if (a == b || a->sort != Sort::Int || b->sort != Sort::Int) {
            return;
        }
        const Term fact = l_->implies(fields, l_->eq(a, b));
        if (!bridged_.insert(fact).second) {
            return;
        }
        std::set<std::string> names;
        (void)collect(fact, names);
        std::vector<logic::Binder> over;
        for (const logic::Binder& x : enclosing_) {
            if (names.contains(x.name)) {
                over.push_back(x);
            }
        }
        facts_.push_back(over.empty() ? fact : l_->forall(over, fact, patterns(fact, over)));
    }

    // A predicate (an invariant or a `where`) of value v; null when it cannot be represented.
    // NOLINTNEXTLINE(misc-no-recursion): a predicate may read fields of other structs
    Term predicate(const hir::Predicate& p, Term v) {
        if (p.body == nullptr || v == nullptr) {
            return nullptr;
        }
        State in;
        in.env[p.self] = v;
        const Term saved_result = result_;
        result_ = nullptr;
        const Term holds = expr(*p.body, in);
        result_ = saved_result;
        return holds;
    }
    // An instance's own (KEEL-125): a generic struct's general one names its parameters.
    [[nodiscard]] const hir::Predicate* invariant_of(hir::TypeId t) const {
        const hir::Adt* a = adt_of(t);
        if (a == nullptr || a->invariant.body == nullptr) {
            return nullptr;
        }
        if (ty(deref(t)).params.empty()) {
            return &a->invariant;
        }
        for (const auto& [instance, p] : a->instance_invariants) {
            if (instance == deref(t)) {
                return &p;
            }
        }
        return nullptr; // not lowered: no value of it is built
    }
    [[nodiscard]] const hir::Predicate* refinement(DefId alias) const {
        const auto it = m_->refinements.find(alias);
        return alias.valid() && it != m_->refinements.end() ? &it->second : nullptr;
    }
    // What a value of type t, declared of the refinement `alias` (if valid), is known to satisfy
    // where it comes from: its struct's invariant and the refinement's `where`. Assumed on the
    // path (not a fact: a value being built has not proven them yet).
    // NOLINTNEXTLINE(misc-no-recursion): a predicate may read fields, which assume theirs
    void assume_value(State& st, hir::TypeId t, DefId alias, Term v) {
        if (v == nullptr || pure_ > 0) {
            return; // inside a quantifier a value is a term of its binders: not one fact
        }
        if (const hir::Predicate* inv = invariant_of(t)) {
            if (const Term g = predicate(*inv, v); g != nullptr) {
                st.path.push_back(g);
            }
        }
        if (const hir::Predicate* w = refinement(alias)) {
            if (const Term g = predicate(*w, v); g != nullptr) {
                st.path.push_back(g);
            }
        }
    }
    // V0012 where a value flows in: its struct's invariant (if `invariant`) and the refinement's
    // `where`, each proven, then known.
    // NOLINTNEXTLINE(misc-no-recursion): through predicate()
    void require_value(State& st, hir::TypeId t, DefId alias, Term v, Span span,
                       const std::string& where, bool invariant = true) {
        if (v == nullptr || pure_ > 0) {
            return;
        }
        if (const hir::Predicate* inv = invariant ? invariant_of(t) : nullptr) {
            check(st, Kind::TypeInvariant, span, predicate(*inv, v),
                  "the invariant of `" + m_->types.name(deref(t)) + "` may not hold " + where);
        }
        if (const hir::Predicate* w = refinement(alias)) {
            check(st, Kind::TypeInvariant, span, predicate(*w, v),
                  "the `where` of a refinement type may not hold " + where);
        }
    }

    // ---- Sequences (KEEL-037)

    static constexpr std::string_view kLen = "%len";
    static constexpr std::string_view kAt = "%at";
    static constexpr std::string_view kAtBool = "%atb";

    // The array, slice or str type behind any references; none for anything else.
    [[nodiscard]] std::optional<hir::TypeId> seq_type(hir::TypeId t) const {
        while (ty(t).kind == hir::TypeKind::Ref) {
            t = ty(t).params[0];
        }
        const hir::TypeKind k = ty(t).kind;
        if (k == hir::TypeKind::Array || k == hir::TypeKind::Slice || k == hir::TypeKind::Seq ||
            k == hir::TypeKind::Str) {
            return t; // a seq is a handle like an array's (KEEL-096); a str its bytes' (KEEL-093)
        }
        return std::nullopt;
    }
    [[nodiscard]] hir::TypeId elem_of(hir::TypeId seq) const {
        return ty(seq).kind == hir::TypeKind::Str ? m_->types.byte() : ty(seq).params[0];
    }
    [[nodiscard]] bool is_str(hir::TypeId t) const {
        return ty(deref(t)).kind == hir::TypeKind::Str;
    }

    // ---- Strings (KEEL-093, std.str(3) WHAT THE PROVER KNOWS)

    // A UTF-8 continuation byte, 10xxxxxx: never a character's first.
    Term continuation(Term b) {
        return l_->all({l_->le(l_->lit(0x80), b), l_->lt(b, l_->lit(0xC0))});
    }
    // std.str's is_boundary: the end, or a byte of `h` that is not a continuation byte.
    Term boundary(Term h, Term k) {
        return l_->any({l_->eq(k, len_of(h)),
                        l_->all({l_->le(l_->lit(0), k), l_->lt(k, len_of(h)),
                                 l_->negate(continuation(at(h, k, m_->types.byte())))})});
    }
    // Every str is valid UTF-8: std.str's own `utf8` of its bytes, when std.str is in the program
    // (outside std.str an opaque fact, until revealed). Without std.str nothing can speak of it.
    [[nodiscard]] const hir::Function* str_spec(std::string_view name, std::size_t arity) const {
        for (const hir::Function& g : m_->functions) {
            if (g.mode == hir::Mode::Spec && g.name.valid() && names_->str(g.name) == name &&
                g.module < m_->modules.size() && m_->modules[g.module] == "std.str" &&
                g.params.size() == arity) {
                return &g;
            }
        }
        return nullptr;
    }

    Term len_of(Term h) { return l_->app(std::string(kLen), {h}, Sort::Int); }
    Term at(Term h, Term i, hir::TypeId elem) {
        const Sort s = sort_of(elem).value_or(Sort::Int);
        return l_->app(std::string(s == Sort::Bool ? kAtBool : kAt), {h, i}, s);
    }
    // A fresh bound variable for a quantified fact.
    logic::Binder binder(std::string_view stem) {
        return {std::string(stem) + std::to_string(binders_++), Sort::Int};
    }

    // What every array or slice handle `h` of type `seq` satisfies: its length (`n` for [T; n],
    // a usize for a slice), and each element's own facts. The element facts are not guarded by
    // the length: an element out of bounds is a value nobody reads, so constraining it is harmless.
    // NOLINTNEXTLINE(misc-no-recursion): nested arrays
    Term seq_range(hir::TypeId seq, Term h) {
        std::vector<Term> parts;
        const Term n = len_of(h);
        if (ty(seq).kind == hir::TypeKind::Array) {
            parts.push_back(l_->eq(n, l_->lit(static_cast<Int128>(ty(seq).len))));
        } else if (ty(seq).kind == hir::TypeKind::Seq) {
            parts.push_back(l_->le(l_->lit(0), n)); // a mathematical length: no upper bound
        } else {
            parts.push_back(l_->le(l_->lit(0), n));
            parts.push_back(l_->le(n, l_->lit(pow2(64) - 1)));
        }
        if (ty(seq).kind == hir::TypeKind::Str) { // std.str(3): valid UTF-8
            // so 0 is a boundary: a str never begins inside a character
            parts.push_back(
                l_->any({l_->eq(n, l_->lit(0)),
                         l_->negate(continuation(at(h, l_->lit(0), m_->types.byte())))}));
            if (utf8_ != nullptr) {
                parts.push_back(l_->app(uf_name(*utf8_), {h}, Sort::Bool)); // and the rest
            }
            if (is_boundary_ != nullptr) { // std.str's is_boundary means what V0016 proves, where
                const logic::Binder k = binder("%b"); // a proof mentions it
                const Term kv = l_->var(k.name, Sort::Int);
                const Term app = l_->app(uf_name(*is_boundary_), {h, kv}, Sort::Bool);
                parts.push_back(l_->forall({k}, l_->eq(app, boundary(h, kv)), {app}));
            }
        }
        const logic::Binder j = binder("%j");
        const Term x = at(h, l_->var(j.name, Sort::Int), elem_of(seq));
        if (const Term r = range(elem_of(seq), x); r != nullptr) {
            parts.push_back(l_->forall({j}, r, {x}));
        }
        return l_->all(parts);
    }

    [[nodiscard]] bool machine(hir::TypeId t) const { return ty(t).kind == hir::TypeKind::Int; }

    // [lo, hi] of a machine integer type (usize and isize are 64-bit).
    [[nodiscard]] std::pair<Int128, Int128> bounds(hir::TypeId t) const {
        const hir::IntInfo info = hir::int_info(ty(t).int_kind);
        if (info.is_signed) {
            return {-pow2(info.bits - 1), pow2(info.bits - 1) - 1};
        }
        return {0, pow2(info.bits) - 1};
    }

    // What every value of type `t` satisfies, or null when nothing needs saying.
    // NOLINTNEXTLINE(misc-no-recursion): references and sequences
    Term range(hir::TypeId t, Term v) {
        if (bv_ && v != nullptr && v->sort == Sort::Bv) {
            return nullptr; // a bit-vector of the type's width is in its range by construction
        }
        if (ty(t).kind == hir::TypeKind::Ref) {
            return range(ty(t).params[0], v);
        }
        if (const auto seq = seq_type(t); seq && sort_of(t)) {
            return seq_range(*seq, v);
        }
        if (machine(t)) {
            const auto [lo, hi] = bounds(t);
            return l_->all({l_->le(l_->lit(lo), v), l_->le(v, l_->lit(hi))});
        }
        if (ty(t).kind == hir::TypeKind::MathInt && ty(t).nat) {
            return l_->le(l_->lit(0), v);
        }
        if (ty(deref(t)).kind == hir::TypeKind::Map) { // KEEL-128: every value is of V's type
            std::vector<Term> parts{l_->le(l_->lit(0), card_of(v))}; // the key count (KEEL-095)
            const auto [b, y] = bound_of(ty(deref(t)).params[0], "%y");
            const Term x = val_of(t, v, y);
            if (const Term r = range(ty(deref(t)).params[1], x); r != nullptr) {
                parts.push_back(l_->forall({b}, r, {x}));
            }
            return l_->all(parts);
        }
        if (ty(deref(t)).kind == hir::TypeKind::Set) {
            return l_->le(l_->lit(0), card_of(v)); // KEEL-096
        }
        if (adt_of(t) != nullptr) {
            return adt_range(t, v);
        }
        return nullptr;
    }

    // A new logic variable for `name` of type `t`, with its range as a fact unless `ranged` is
    // false; null when the type is not representable. Versions are numbered per name: `x`, then
    // `x@1`, `x@2`.
    Term fresh(const std::string& name, hir::TypeId t, bool versioned = true, bool ranged = true) {
        const auto sort = sort_of(t);
        if (!sort || pure_ > 0) {
            return nullptr; // inside a quantifier a fresh variable would be one value for all
        }
        if (*sort == Sort::Bv && !machine(t)) {
            return nullptr; // an int with no value to bound it: not a bit-vector (define())
        }
        const std::string base = name.empty() ? "%t" : name;
        const unsigned n = versions_[base]++;
        const std::string vname = versioned || n > 0 ? base + "@" + std::to_string(n + 1) : base;
        const Term v =
            *sort == Sort::Bv ? l_->bv_var(vname, machine_rep(t).width) : l_->var(vname, *sort);
        if (const Term r = ranged ? range(t, v) : nullptr; r != nullptr) {
            facts_.push_back(r);
        }
        return v;
    }

    // A fresh variable equal to `value` (or any value of `t`, when `value` is null). A variable
    // defined as a value is not given its type's range: facts_ hold on every path, and the range
    // of `c - 48` defined in a branch where `c >= 48` would say `c >= 48` everywhere (BUG-0039).
    // The value's own range is what its operations' obligations proved, on its path.
    Term define(const std::string& name, hir::TypeId t, Term value) {
        if (pure_ > 0) {
            return value; // a term of the bound variables, not a variable defined once
        }
        if (bv_ && value != nullptr && value->sort == Sort::Bv && !machine(t)) {
            // an int: a bit-vector as wide as its value's (KEEL-088)
            const std::string base = name.empty() ? "%t" : name;
            const unsigned n = versions_[base]++;
            const Term v = l_->bv_var(base + "@" + std::to_string(n + 1), value->width);
            facts_.push_back(l_->eq(v, value));
            return v;
        }
        const auto sort = sort_of(t);
        const bool known = value != nullptr && sort && value->sort == *sort;
        const Term v = fresh(name, t, true, !known);
        if (v != nullptr && value != nullptr && value->sort == v->sort) {
            facts_.push_back(l_->eq(v, value));
        }
        return v;
    }

    [[nodiscard]] std::string local_name(hir::LocalId id) const {
        const hir::Local& local = (*m_)[id];
        return local.name.valid() ? std::string(names_->str(local.name)) : "";
    }

    // ---- Obligations

    // The source variables a failure is about (KEEL-034): those in scope, at their current
    // versions, that the goal or the path mentions. Variables only the shared facts mention
    // (every version has its range) would be noise.
    // Adds the names of the variables in `t` to `names`; true when one was new.
    static bool collect(Term t, std::set<std::string>& names) {
        bool grew = false;
        std::vector<Term> todo{t};
        while (!todo.empty()) {
            const Term x = todo.back();
            todo.pop_back();
            if (x->op == logic::Op::Var && names.insert(x->name).second) {
                grew = true;
            }
            todo.insert(todo.end(), x->kids.begin(), x->kids.end());
        }
        return grew;
    }

    [[nodiscard]] std::vector<SourceVar> snapshot(const State& st, Term goal) const {
        std::set<std::string> mentioned;
        for (const Term t : st.path) {
            (void)collect(t, mentioned);
        }
        (void)collect(goal, mentioned);
        // A local defined from others is mentioned through its definition: follow definitions.
        for (bool grew = true; grew;) {
            grew = false;
            for (const Term f : facts_) {
                const bool definition = f->op == logic::Op::Eq && f->kids[0]->op == logic::Op::Var;
                if (definition && mentioned.contains(f->kids[0]->name)) {
                    grew = collect(f->kids[1], mentioned) || grew;
                }
            }
        }
        std::vector<SourceVar> vars;
        for (const auto& [id, t] : st.env) {
            const hir::Local& local = (*m_)[id];
            if (local.name.valid() && t != nullptr && t->op == logic::Op::Var &&
                mentioned.contains(t->name)) {
                SourceVar v;
                v.name = std::string(names_->str(local.name));
                v.logic = t->name;
                v.type = local.type;
                vars.push_back(std::move(v));
            }
        }
        return vars;
    }

    // For each array or slice in a counterexample: constants equal to its length and its first
    // elements, so the model reports them (KEEL-037). Definitions of fresh names: they constrain
    // nothing.
    void probe(Obligation& o) {
        constexpr std::size_t kShown = 8;
        for (SourceVar& v : o.vars) {
            if (adt_of(v.type) != nullptr) {
                probe_adt(o, v);
                continue;
            }
            const auto seq = seq_type(v.type);
            if (!seq) {
                continue;
            }
            const Term h = l_->var(v.logic, Sort::Int);
            v.len = "%cex.len." + v.logic;
            o.query.assumptions.push_back(l_->eq(l_->var(v.len, Sort::Int), len_of(h)));
            const hir::TypeId elem = elem_of(*seq);
            if (seq_type(elem) || !sort_of(elem)) {
                continue; // nested: shown as its length only
            }
            const std::size_t n = ty(*seq).kind == hir::TypeKind::Array
                                      ? std::min<std::size_t>(kShown, ty(*seq).len)
                                      : kShown;
            for (std::size_t k = 0; k < n; ++k) {
                v.elems.push_back("%cex.at." + v.logic + "." + std::to_string(k));
                const Term x = at(h, l_->lit(static_cast<Int128>(k)), elem);
                o.query.assumptions.push_back(l_->eq(l_->var(v.elems.back(), x->sort), x));
            }
        }
    }

    // A struct's fields, or an enum's variant number and payloads, as constants of the query.
    void probe_adt(Obligation& o, SourceVar& v) {
        const hir::TypeId t = deref(v.type);
        const hir::Adt& a = *adt_of(t);
        const Term h = l_->var(v.logic, Sort::Int);
        const auto part = [&](const std::string& label, const std::string& name, hir::TypeId pt,
                              Term x) {
            const bool flat = x != nullptr && adt_of(pt) == nullptr && !seq_type(pt);
            if (flat) {
                o.query.assumptions.push_back(l_->eq(l_->var(name, x->sort), x));
            }
            return SourceVar::Part{label, flat ? name : std::string(), pt};
        };
        if (!a.is_enum) {
            v.shape = m_->types.name(t);
            for (std::size_t i = 0; i < a.fields.size(); ++i) {
                const std::string label(names_->str(a.fields[i].name));
                v.fields.push_back(part(label, "%cex.f." + v.logic + "." + label, field_type(t, i),
                                        field_of(t, i, h)));
            }
            return;
        }
        v.tag = "%cex.tag." + v.logic;
        o.query.assumptions.push_back(l_->eq(l_->var(v.tag, Sort::Int), tag_of(t, h)));
        for (std::size_t k = 0; k < a.variants.size(); ++k) {
            v.variants.emplace_back(names_->str(a.variants[k].name));
            std::vector<SourceVar::Part> ps;
            for (std::size_t j = 0; j < a.variants[k].payload.size(); ++j) {
                ps.push_back(part(
                    "", "%cex.p." + v.logic + "." + std::to_string(k) + "." + std::to_string(j),
                    payload_type(t, k, j), payload_of(t, k, j, h)));
            }
            v.payloads.push_back(std::move(ps));
        }
    }

    // Prove `goal` here, then know it.
    void check(State& st, Kind kind, Span span, Term goal, std::string detail,
               std::optional<Span> related = std::nullopt, std::string related_label = {}) {
        if (st.done || trusted_ > 0) { // nothing inside a trusted block is proven
            return;
        }
        if (quiet_ > 0) { // inside a transparent fn's body: proven by its own proof, so known
            if (goal != nullptr) {
                st.path.push_back(goal);
            }
            return;
        }
        if (goal == nullptr) {
            unsupported(st, span, why_.empty() ? "the prover cannot reason about this yet" : why_);
            return;
        }
        if (goal->op == logic::Op::True) {
            return; // nothing to prove
        }
        Obligation o;
        o.kind = kind;
        o.span = span;
        o.related = related;
        o.related_label = std::move(related_label);
        o.function = fn_name_;
        o.detail = std::move(detail);
        relevant(o, st, goal);
        o.query.goal = goal;
        o.vars = snapshot(st, goal);
        probe(o);
        out_->push_back(std::move(o));
        st.path.push_back(goal);
    }

    void unsupported(const State& st, Span span, const std::string& reason) {
        if (st.done || quiet_ > 0 || trusted_ > 0 || !reported_.insert({span.lo, span.hi}).second) {
            return; // one V0011 per construct; inside a transparent body the value is unknown,
                    // and the goal that needs it is reported where it stands
        }
        Obligation o;
        o.kind = Kind::Unsupported;
        o.span = span;
        o.function = fn_name_;
        o.detail = reason;
        out_->push_back(std::move(o));
    }

    // V0007 with nothing to prove it from: a `while` or a recursive function with no `decreases`.
    // Its goal is `false`, and no counterexample is listed: any state would be one.
    void no_measure(const State& st, Span span, std::string detail) {
        if (st.done || diverges() || trusted_ > 0 || !reported_.insert({span.lo, span.hi}).second) {
            return;
        }
        Obligation o;
        o.kind = Kind::Termination;
        o.span = span;
        o.function = fn_name_;
        o.detail = std::move(detail);
        relevant(o, st, l_->truth(false));
        o.query.goal = l_->truth(false);
        out_->push_back(std::move(o));
    }

    // A function returning `never` need not terminate (keel-functions(7) TERMINATION).
    [[nodiscard]] bool diverges() const { return ty(fn_->ret).kind == hir::TypeKind::Never; }

    // `fresh` is lexicographically below `old`, each compared component `>= 0`:
    //   (0 <= o0 && f0 < o0) || (f0 == o0 && <the rest>), and false when nothing is left.
    Term lex_below(const std::vector<Term>& fresh, const std::vector<Term>& old) {
        const std::size_t n = std::min(fresh.size(), old.size());
        Term below = l_->truth(false);
        for (std::size_t i = n; i-- > 0;) {
            below = l_->any({l_->all({l_->le(l_->lit(0), old[i]), l_->lt(fresh[i], old[i])}),
                             l_->all({l_->eq(fresh[i], old[i]), below})});
        }
        return below;
    }

    // Why the origin of an Opaque node is not proved yet, by the wave that proves it.
    static std::string opaque_reason(const ast::Expr* origin) {
        if (origin == nullptr) {
            return "this construct is not proved yet";
        }
        const ast::ExprKind k = origin->kind;
        if (k == ast::ExprKind::Quant) {
            return "quantifiers are proved from W2";
        }
        if (k == ast::ExprKind::Match) {
            return "`match` is proved from W3";
        }
        if (k == ast::ExprKind::StructLit || k == ast::ExprKind::Field ||
            k == ast::ExprKind::SelfValue) {
            return "structs and their fields are proved from W3";
        }
        if (k == ast::ExprKind::Try) {
            return "`?` is proved from W4 (KEEL-027)";
        }
        return "this construct is not proved yet";
    }

    // ---- Expressions

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Term expr(const hir::Expr& e, State& st) {
        if (st.done) {
            return nullptr;
        }
        if (bv_) {
            if (const std::optional<Term> v = bv_expr(e, st)) {
                return *v; // keel-proving(7) BIT-VECTOR PROOFS (KEEL-088)
            }
        }
        switch (e.kind) {
        case hir::ExprKind::Int: {
            const auto v = static_cast<Int128>(e.value);
            return l_->lit(e.negative ? -v : v);
        }
        case hir::ExprKind::Bool:
            return l_->truth(e.value != 0);
        case hir::ExprKind::Str:
            return string_literal(e);
        case hir::ExprKind::Local: {
            const auto it = st.env.find(e.local);
            return it == st.env.end() ? nullptr : it->second;
        }
        case hir::ExprKind::Item:
            return item(e);
        case hir::ExprKind::Builtin:
            return nullptr; // a function, not a value
        case hir::ExprKind::Unary:
            return unary(e, st);
        case hir::ExprKind::Binary:
            return binary(e, st);
        case hir::ExprKind::Cast:
            return cast(e, st);
        case hir::ExprKind::Call:
            return call(e, st);
        case hir::ExprKind::If:
            return if_expr(e, st);
        case hir::ExprKind::Block:
            return block(e, st);
        case hir::ExprKind::Result:
            return result_;
        case hir::ExprKind::Old: {
            State at_entry = st;
            at_entry.env = entry_;
            for (const hir::LocalId b : bound_) { // a quantifier's or a pattern's variables
                                                  // are not "at entry" (KEEL-040)
                at_entry.env[b] = st.env[b];
            }
            const Term v = expr(*e.kids[0], at_entry);
            st.path = at_entry.path;
            return v;
        }
        case hir::ExprKind::Index:
            return index(e, st);
        case hir::ExprKind::Array:
            return array(e, st);
        case hir::ExprKind::Repeat:
            return repeat(e, st);
        case hir::ExprKind::Len: {
            const Term h = expr(*e.kids[0], st);
            const hir::TypeKind held = ty(deref(e.kids[0]->type)).kind;
            if (held == hir::TypeKind::Set || held == hir::TypeKind::Map) {
                return h == nullptr ? nullptr : card_of(h); // KEEL-096; KEEL-095
            }
            const auto seq = seq_type(e.kids[0]->type);
            if (!seq) {
                return unknown("the length of a `" + m_->types.name(e.kids[0]->type) +
                               "`"); // not "some usize": a goal needing it is unsupported
            }
            if (ty(*seq).kind == hir::TypeKind::Array) {
                return l_->lit(static_cast<Int128>(ty(*seq).len));
            }
            return h == nullptr ? nullptr : len_of(h);
        }
        case hir::ExprKind::Quant:
            return quantifier(e, st);
        case hir::ExprKind::StructLit:
            return struct_literal(e, st);
        case hir::ExprKind::Field:
            return field(e, st);
        case hir::ExprKind::Variant:
            return variant(e, st);
        case hir::ExprKind::Match:
            return match(e, st);
        case hir::ExprKind::SpecOp:
            return spec_op(e, st);
        case hir::ExprKind::Opaque: {
            const std::string reason = opaque_reason(e.origin);
            if (e.mode == hir::Mode::Exec) {
                unsupported(st, e.span, reason);
            }
            return unknown(reason);
        }
        case hir::ExprKind::Asm:
            asm_expr(e, st);
            return nullptr;       // ()
        case hir::ExprKind::Temp: // drop elaboration's, after the proofs: never here (KEEL-073)
            unsupported(st, e.span, "a temporary of drop elaboration, which runs after the proofs");
            return unknown("drop elaboration");
        }
        return nullptr;
    }

    Term unknown(std::string reason) {
        why_ = std::move(reason);
        return nullptr;
    }

    // NOLINTNEXTLINE(misc-no-recursion): a const's value is an expression
    Term item(const hir::Expr& e) {
        const auto c = consts_->find(e.def);
        if (c == consts_->end() || c->second->value == nullptr) {
            return nullptr;
        }
        State none;
        return expr(*c->second->value, none);
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Term unary(const hir::Expr& e, State& st) {
        const Term x = expr(*e.kids[0], st);
        if (e.unop == ast::UnOp::Not) {
            if (x != nullptr && x->sort == Sort::Bool) {
                return l_->negate(x);
            }
            return define("", e.type, nullptr); // bitwise not: some value of the type
        }
        if (e.unop == ast::UnOp::Neg) {
            if (x == nullptr) {
                return nullptr;
            }
            const Term v = l_->neg(x);
            overflow(st, e, v, "negation");
            return v;
        }
        return x; // & &mut *: references are read through (a `&mut` argument: call())
    }

    // V0003 (KEEL-033): an exec operation's mathematical result fits its type.
    void overflow(State& st, const hir::Expr& e, Term v, std::string_view what) {
        if (e.mode != hir::Mode::Exec || !machine(e.type)) {
            return;
        }
        const std::string t(hir::int_info(ty(e.type).int_kind).name);
        check(st, Kind::Overflow, e.span, range(e.type, v),
              t + " " + std::string(what) + " may overflow");
    }

    // x mod 2^n, read back as the type's value: what +% -% *% compute.
    Term wrap(hir::TypeId t, Term v) {
        // only a machine integer has a width; an `int` here would wrap at a default one (BUG-0057)
        KEEL_ASSERT(ty(t).kind == hir::TypeKind::Int, "a wrapping operation on a non-machine type");
        const hir::IntInfo info = hir::int_info(ty(t).int_kind);
        const Term m = l_->lit(pow2(info.bits));
        if (!info.is_signed) {
            return l_->mod(v, m);
        }
        const Term half = l_->lit(pow2(info.bits - 1));
        return l_->sub(l_->mod(l_->add({v, half}), m), half);
    }

    // Keel's division truncates toward zero (keel-arith(7)); SMT-LIB's div is Euclidean, which
    // agrees on non-negative operands, so divide the magnitudes and restore the sign.
    Term trunc_div(Term a, Term b) {
        const auto abs = [this](Term x) { return l_->ite(l_->le(l_->lit(0), x), x, l_->neg(x)); };
        const Term q = l_->div(abs(a), abs(b));
        const Term same_sign = l_->iff(l_->le(l_->lit(0), a), l_->lt(l_->lit(0), b));
        return l_->ite(same_sign, q, l_->neg(q));
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Term binary(const hir::Expr& e, State& st) {
        using ast::BinOp;
        const BinOp op = e.binop;
        if (op == BinOp::And || op == BinOp::Or || op == BinOp::Implies) {
            return junction(e, st); // the right side is evaluated only when it matters
        }
        const Term a = expr(*e.kids[0], st);
        const Term b = expr(*e.kids[1], st);
        const bool known = a != nullptr && b != nullptr;
        const bool ints = known && a->sort == Sort::Int && b->sort == Sort::Int;
        switch (op) {
        case BinOp::Iff:
            return known ? l_->iff(a, b) : nullptr;
        case BinOp::Eq:
        case BinOp::Ne: { // structs and enums: field by field (KEEL-040)
            const Term eq = equal(e.kids[0]->type, a, b);
            if (eq == nullptr) {
                return nullptr;
            }
            return op == BinOp::Eq ? eq : l_->negate(eq);
        }
        case BinOp::Lt:
            return ints ? l_->lt(a, b) : nullptr;
        case BinOp::Le:
            return ints ? l_->le(a, b) : nullptr;
        case BinOp::Gt:
            return ints ? l_->gt(a, b) : nullptr;
        case BinOp::Ge:
            return ints ? l_->ge(a, b) : nullptr;
        case BinOp::Add:
        case BinOp::Sub:
        case BinOp::Mul: {
            if (!ints) {
                return nullptr;
            }
            Term v = l_->mul({a, b});
            std::string_view what = "multiplication";
            if (op == BinOp::Add) {
                v = l_->add({a, b});
                what = "addition";
            } else if (op == BinOp::Sub) {
                v = l_->sub(a, b);
                what = "subtraction";
            }
            overflow(st, e, v, what);
            return v;
        }
        case BinOp::AddWrap:
            return ints ? wrap(e.type, l_->add({a, b})) : nullptr;
        case BinOp::SubWrap:
            return ints ? wrap(e.type, l_->sub(a, b)) : nullptr;
        case BinOp::MulWrap:
            return ints ? wrap(e.type, l_->mul({a, b})) : nullptr;
        case BinOp::Div:
        case BinOp::Rem: {
            if (!ints) {
                return nullptr;
            }
            division(st, e, a, b);
            const Term q = trunc_div(a, b);
            return op == BinOp::Div ? q : l_->sub(a, l_->mul({b, q}));
        }
        case BinOp::Shl:
        case BinOp::Shr:
            if (b != nullptr && b->sort == Sort::Int) {
                shift(st, e, b);
            }
            return define("", e.type, nullptr); // some value of the type (exact: @bitvector, W2)
        case BinOp::BitAnd:
        case BinOp::BitOr:
        case BinOp::BitXor:
            if (known && a->sort == Sort::Bool) {
                if (op == BinOp::BitAnd) {
                    return l_->all({a, b});
                }
                return op == BinOp::BitOr ? l_->any({a, b}) : l_->negate(l_->iff(a, b));
            }
            return define("", e.type, nullptr);
        case BinOp::Range:
        case BinOp::RangeIncl:
            return unknown("ranges are proved from W2");
        case BinOp::And:
        case BinOp::Or:
        case BinOp::Implies:
            break;
        }
        return nullptr;
    }

    // V0009 (KEEL-033): in exec code, the divisor is not zero, and for signed types the division
    // is not MIN / -1 (whose result does not fit).
    void division(State& st, const hir::Expr& e, Term a, Term b) {
        if (e.mode != hir::Mode::Exec || !machine(e.type)) {
            return;
        }
        const hir::IntInfo info = hir::int_info(ty(e.type).int_kind);
        Term ok = l_->negate(l_->eq(b, l_->lit(0)));
        std::string detail = "the divisor may be zero";
        if (info.is_signed) {
            const Term min_by_minus_one =
                l_->all({l_->eq(a, l_->lit(bounds(e.type).first)), l_->eq(b, l_->lit(-1))});
            ok = l_->all({ok, l_->negate(min_by_minus_one)});
            detail += ", or the division may be " + std::string(info.name) + ".MIN / -1";
        }
        check(st, Kind::DivisionByZero, e.span, ok, detail);
    }

    // V0015 (KEEL-033): in exec code, 0 <= amount < bit width.
    void shift(State& st, const hir::Expr& e, Term amount) {
        if (e.mode != hir::Mode::Exec || !machine(e.type)) {
            return;
        }
        const unsigned bits = hir::int_info(ty(e.type).int_kind).bits;
        check(st, Kind::Shift, e.span,
              l_->all({l_->le(l_->lit(0), amount), l_->lt(amount, l_->lit(bits))}),
              "the shift amount may not be below " + std::to_string(bits));
    }

    // a && b, a || b, a ==> b: b is evaluated (and its obligations made) only on the path where
    // it decides the value.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term junction(const hir::Expr& e, State& st) {
        const Term a = expr(*e.kids[0], st);
        State right = st;
        if (a != nullptr) {
            right.path.push_back(e.binop == ast::BinOp::Or ? l_->negate(a) : a);
        }
        const Term b = expr(*e.kids[1], right);
        // The right side's definitions are facts already; what it learned (a callee's ensures, an
        // assert) holds under the condition it was evaluated on, as an `if` branch's (KEEL-090).
        if (a != nullptr && right.path.size() > st.path.size() + 1) {
            const std::vector<Term> learned(right.path.begin() +
                                                static_cast<std::ptrdiff_t>(st.path.size() + 1),
                                            right.path.end());
            st.path.push_back(
                l_->implies(e.binop == ast::BinOp::Or ? l_->negate(a) : a, l_->all(learned)));
        }
        if (a == nullptr || b == nullptr) {
            return nullptr;
        }
        if (e.binop == ast::BinOp::And) {
            return l_->all({a, b});
        }
        return e.binop == ast::BinOp::Or ? l_->any({a, b}) : l_->implies(a, b);
    }

    // V0010 (KEEL-033): `as` keeps the value, so in exec code the value must fit the target.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term cast(const hir::Expr& e, State& st) {
        const Term x = expr(*e.kids[0], st);
        if (x == nullptr || x->sort != Sort::Int) {
            return x;
        }
        if (e.mode == hir::Mode::Exec && machine(e.type)) {
            check(st, Kind::Cast, e.span, range(e.type, x),
                  "the value may not fit " + std::string(hir::int_info(ty(e.type).int_kind).name));
        }
        return x;
    }

    // ---- Bit-vectors (keel-proving(7) BIT-VECTOR PROOFS, KEEL-088)
    //
    // In a @bitvector function a machine integer is a bit-vector of its type's width, and an
    // `int` one of the width its interval needs: unsigned when it is never negative, two's
    // complement otherwise. The interval comes from the types and literals it is built of, so
    // the arithmetic of contracts stays exact. An operation works in a width that holds its
    // operands and its result; an exec operation's result is the low bits, and what must fit
    // is checked in the wide one.

    struct Ival {
        Int128 lo = 0;
        Int128 hi = 0;
    };
    struct Rep {
        unsigned width = 0;
        bool is_signed = false;
    };

    // Bits for 0..hi, and for lo..hi as two's complement.
    static unsigned ubits(Int128 hi) {
        unsigned n = 1;
        while (n < 127 && (Int128{1} << n) <= hi) {
            ++n;
        }
        return n;
    }
    static unsigned sbits(const Ival& v) {
        unsigned n = 1;
        while (n < 128 && (v.lo < -(Int128{1} << (n - 1)) || v.hi > (Int128{1} << (n - 1)) - 1)) {
            ++n;
        }
        return n;
    }
    static std::optional<Rep> rep_of(const Ival& v) {
        const Rep r = v.lo >= 0 ? Rep{ubits(v.hi), false} : Rep{sbits(v), true};
        return r.width <= logic::kMaxBvWidth ? std::optional(r) : std::nullopt;
    }
    // A representation that holds every one of the intervals, unsigned when none is negative.
    static std::optional<Rep> common(const std::vector<Ival>& vs) {
        const bool negative =
            std::any_of(vs.begin(), vs.end(), [](const Ival& v) { return v.lo < 0; });
        unsigned w = 1;
        for (const Ival& v : vs) {
            w = std::max(w, negative ? sbits(v) : ubits(v.hi));
        }
        return w <= logic::kMaxBvWidth ? std::optional(Rep{w, negative}) : std::nullopt;
    }
    [[nodiscard]] Rep machine_rep(hir::TypeId t) const {
        const hir::IntInfo info = hir::int_info(ty(t).int_kind);
        return {info.bits, info.is_signed};
    }

    // The values an integer expression of a @bitvector function can take, or nothing when no
    // bound follows from its types and literals.
    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    std::optional<Ival> ival(const hir::Expr& e) {
        if (machine(e.type)) {
            const auto [lo, hi] = bounds(e.type);
            return Ival{lo, hi};
        }
        if (ty(e.type).kind != hir::TypeKind::MathInt) {
            return std::nullopt;
        }
        using K = hir::ExprKind;
        if (e.kind == K::Int) {
            const auto v = static_cast<Int128>(e.value);
            return Ival{e.negative ? -v : v, e.negative ? -v : v};
        }
        if (e.kind == K::Local) {
            const auto it = int_ivals_.find(e.local);
            return it == int_ivals_.end() ? std::nullopt : std::optional(it->second);
        }
        if (e.kind == K::Old || e.kind == K::Cast) {
            return ival(*e.kids[0]);
        }
        if (e.kind == K::Block) {
            return e.kids.empty() || !e.stmts.empty() ? std::nullopt : ival(*e.kids[0]);
        }
        if (e.kind == K::If) {
            const auto a = e.kids.size() >= 3 ? ival(*e.kids[1]) : std::nullopt;
            const auto b = e.kids.size() >= 3 ? ival(*e.kids[2]) : std::nullopt;
            if (!a || !b) {
                return std::nullopt;
            }
            return Ival{std::min(a->lo, b->lo), std::max(a->hi, b->hi)};
        }
        if (e.kind == K::Call) {
            return call_ival(e);
        }
        if (e.kind == K::Unary) {
            const auto x = ival(*e.kids[0]);
            if (!x || x->lo == std::numeric_limits<Int128>::min()) {
                return std::nullopt;
            }
            if (e.unop == ast::UnOp::Neg) {
                return Ival{-x->hi, -x->lo};
            }
            if (e.unop == ast::UnOp::Not && x->hi < std::numeric_limits<Int128>::max()) {
                return Ival{-x->hi - 1, -x->lo - 1}; // !x is -x - 1 in two's complement
            }
            return std::nullopt;
        }
        if (e.kind != K::Binary) {
            return std::nullopt;
        }
        const auto a = ival(*e.kids[0]);
        const auto b = ival(*e.kids[1]);
        if (!a || !b) {
            return std::nullopt;
        }
        using B = ast::BinOp;
        const B op = e.binop;
        if (op == B::Add || op == B::Sub || op == B::Mul) {
            return ring(op, *a, *b);
        }
        if (op == B::Div || op == B::Rem) {
            if (a->lo == std::numeric_limits<Int128>::min()) {
                return std::nullopt;
            }
            const Int128 m = std::max(-a->lo, a->hi);
            if (a->lo >= 0 && b->lo >= 0) {
                return Ival{0,
                            op == B::Div ? a->hi : std::min(a->hi, std::max<Int128>(b->hi - 1, 0))};
            }
            return Ival{-m, m};
        }
        if (op == B::BitAnd || op == B::BitOr || op == B::BitXor) {
            if (a->lo >= 0 && b->lo >= 0) {
                if (op == B::BitAnd) {
                    return Ival{0, std::min(a->hi, b->hi)};
                }
                const unsigned w = std::max(ubits(a->hi), ubits(b->hi));
                return w >= 127 ? std::nullopt : std::optional(Ival{0, (Int128{1} << w) - 1});
            }
            const unsigned w = std::max(sbits(*a), sbits(*b));
            return w >= 127
                       ? std::nullopt
                       : std::optional(Ival{-(Int128{1} << (w - 1)), (Int128{1} << (w - 1)) - 1});
        }
        return std::nullopt;
    }

    // A spec call's values: its body's, with its parameters' values those of the arguments.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::optional<Ival> call_ival(const hir::Expr& e) {
        const hir::Expr& callee = *e.kids[0];
        const auto f = callee.kind == hir::ExprKind::Item ? fns_->find(callee.def) : fns_->end();
        if (f == fns_->end() || f->second->body == nullptr || f->second->mode != hir::Mode::Spec ||
            ival_depth_ > 16) {
            return std::nullopt;
        }
        const hir::Function& g = *f->second;
        for (std::size_t i = 0; i < g.params.size() && i + 1 < e.kids.size(); ++i) {
            if (!machine((*m_)[g.params[i]].type)) {
                const auto a = ival(*e.kids[i + 1]);
                if (!a) {
                    return std::nullopt;
                }
                int_ivals_[g.params[i]] = *a;
            }
        }
        ++ival_depth_;
        const auto r = ival(*g.body);
        --ival_depth_;
        return r;
    }

    // How expression `e`'s value is held: its type's, or its interval's for an int.
    std::optional<Rep> rep_of_expr(const hir::Expr& e) {
        if (machine(e.type)) {
            return machine_rep(e.type);
        }
        const auto v = ival(e);
        return v ? rep_of(*v) : std::nullopt;
    }

    // `t`, held as `from`, held as `to`: extended by its own sign, or its low bits.
    Term fit(Term t, Rep from, Rep to) {
        if (to.width >= from.width) {
            return l_->bv_extend(t, to.width, from.is_signed);
        }
        return l_->bv_extract(t, to.width - 1, 0);
    }
    Term widen(Term t, Rep from, unsigned width) { return l_->bv_extend(t, width, from.is_signed); }

    // An argument bound to a callee's parameter: its value as the parameter holds it (in a
    // @bitvector function; otherwise the value itself).
    Term bv_bind(hir::LocalId p, const hir::Expr& arg, Term v) {
        if (!bv_ || v == nullptr || v->sort != Sort::Bv) {
            return v;
        }
        const auto from = rep_of_expr(arg);
        if (!from) {
            return nullptr;
        }
        if (machine((*m_)[p].type)) {
            return fit(v, *from, machine_rep((*m_)[p].type));
        }
        if (const auto a = ival(arg)) {
            int_ivals_[p] = *a;
        }
        return v;
    }

    // `lo <= x <= hi` for x held as `r`; a side outside what `r` can hold is true.
    Term within(Term x, Rep r, Ival range) {
        std::vector<Term> parts;
        const unsigned w = r.width;
        const Int128 min = r.is_signed ? -(Int128{1} << (w - 1)) : 0;
        Int128 max = std::numeric_limits<Int128>::max();
        if (r.is_signed) {
            max = (Int128{1} << (w - 1)) - 1;
        } else if (w < 127) {
            max = (Int128{1} << w) - 1;
        }
        const std::string le = r.is_signed ? "bvsle" : "bvule";
        if (range.lo > min) {
            parts.push_back(l_->bv(le, {l_->bv_lit(range.lo, w), x}));
        }
        if (range.hi < max) {
            parts.push_back(l_->bv(le, {x, l_->bv_lit(range.hi, w)}));
        }
        return l_->all(parts);
    }

    Term bv_unsupported(const hir::Expr& e, State& st, const std::string& what) {
        const std::string reason = what + " in a @bitvector function";
        if (e.mode == hir::Mode::Exec) {
            unsupported(st, e.span, reason + " (keel-proving(7) BIT-VECTOR PROOFS)");
        }
        return unknown(reason);
    }

    // The bit-vector meaning of `e`, or nothing when the usual one applies (a bool, a local, a
    // call, control flow): those build no integer term of their own.
    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    std::optional<Term> bv_expr(const hir::Expr& e, State& st) {
        using K = hir::ExprKind;
        if (e.kind == K::Int) {
            const auto r = rep_of_expr(e);
            if (!r) {
                return bv_unsupported(e, st, "an integer too wide for bit-vectors");
            }
            const auto v = static_cast<Int128>(e.value);
            return l_->bv_lit(e.negative ? -v : v, r->width);
        }
        if (e.kind == K::Unary) {
            if (e.unop == ast::UnOp::Not || e.unop == ast::UnOp::Neg) {
                return bv_unary(e, st);
            }
            return bv_unsupported(e, st, "a reference");
        }
        if (e.kind == K::Binary) {
            return bv_binary(e, st);
        }
        if (e.kind == K::Cast) {
            return bv_cast(e, st);
        }
        if (e.kind == K::Quant) {
            return bv_unsupported(e, st, "a quantifier");
        }
        if (e.kind == K::Index || e.kind == K::Array || e.kind == K::Repeat || e.kind == K::Len) {
            return bv_unsupported(e, st, "an array or a slice");
        }
        if (e.kind == K::StructLit || e.kind == K::Field || e.kind == K::Variant ||
            e.kind == K::Match) {
            return bv_unsupported(e, st, "a struct or an enum");
        }
        if (e.kind == K::SpecOp) {
            return bv_unsupported(e, st, "a seq, set or map");
        }
        if (e.kind == K::Str) {
            return bv_unsupported(e, st, "a string");
        }
        return std::nullopt;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Term bv_unary(const hir::Expr& e, State& st) {
        const Term x = expr(*e.kids[0], st);
        if (x == nullptr) {
            return nullptr;
        }
        if (x->sort == Sort::Bool) {
            return e.unop == ast::UnOp::Not ? l_->negate(x) : nullptr;
        }
        const auto rx = rep_of_expr(*e.kids[0]);
        const auto ix = ival(*e.kids[0]);
        if (machine(e.type) && e.unop == ast::UnOp::Not) {
            return l_->bv("bvnot", {x}); // the bits flipped
        }
        // -x, or (an int's) !x: exactly, in a width holding x and the result
        const auto re = rep_of_expr(e);
        Ival exact{};
        if (ix && ix->lo != std::numeric_limits<Int128>::min()) {
            exact =
                e.unop == ast::UnOp::Neg ? Ival{-ix->hi, -ix->lo} : Ival{-ix->hi - 1, -ix->lo - 1};
        }
        const auto w = rx && ix && re ? common({*ix, exact, Ival{0, 0}}) : std::nullopt;
        if (!w) {
            return bv_unsupported(e, st, "an integer too wide for bit-vectors");
        }
        const Rep wide = *w;
        const Term wx = widen(x, *rx, wide.width);
        const Term v = l_->bv(e.unop == ast::UnOp::Neg ? "bvneg" : "bvnot", {wx});
        if (machine(e.type) && e.mode == hir::Mode::Exec) {
            const auto [lo, hi] = bounds(e.type);
            check(st, Kind::Overflow, e.span, within(v, wide, Ival{lo, hi}),
                  std::string(hir::int_info(ty(e.type).int_kind).name) + " negation may overflow");
        }
        return fit(v, wide, *re);
    }

    // The exact interval of a ring operation a op b.
    static std::optional<Ival> ring(ast::BinOp op, const Ival& a, const Ival& b) {
        Ival r;
        if (op == ast::BinOp::Add) {
            if (__builtin_add_overflow(a.lo, b.lo, &r.lo) ||
                __builtin_add_overflow(a.hi, b.hi, &r.hi)) {
                return std::nullopt;
            }
            return r;
        }
        if (op == ast::BinOp::Sub) {
            if (__builtin_sub_overflow(a.lo, b.hi, &r.lo) ||
                __builtin_sub_overflow(a.hi, b.lo, &r.hi)) {
                return std::nullopt;
            }
            return r;
        }
        Int128 c0 = 0;
        Int128 c1 = 0;
        Int128 c2 = 0;
        Int128 c3 = 0;
        if (__builtin_mul_overflow(a.lo, b.lo, &c0) || __builtin_mul_overflow(a.lo, b.hi, &c1) ||
            __builtin_mul_overflow(a.hi, b.lo, &c2) || __builtin_mul_overflow(a.hi, b.hi, &c3)) {
            return std::nullopt;
        }
        return Ival{std::min({c0, c1, c2, c3}), std::max({c0, c1, c2, c3})};
    }

    // Where an operator's two sides and its result meet: the operands' own representation when
    // they share one, else one that holds all three intervals.
    static std::optional<Rep> joint(bool same, Rep ra, Ival ia, Ival ib,
                                    const std::optional<Ival>& ie) {
        if (same) {
            return ra;
        }
        if (!ie) {
            return std::nullopt;
        }
        return common({ia, ib, *ie});
    }

    // The bit-vector function of + - * (wrapping or not).
    static std::string ring_fn(ast::BinOp op) {
        if (op == ast::BinOp::Add || op == ast::BinOp::AddWrap) {
            return "bvadd";
        }
        if (op == ast::BinOp::Sub || op == ast::BinOp::SubWrap) {
            return "bvsub";
        }
        return "bvmul";
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Term bv_binary(const hir::Expr& e, State& st) {
        using ast::BinOp;
        const BinOp op = e.binop;
        if (op == BinOp::And || op == BinOp::Or || op == BinOp::Implies) {
            return junction(e, st);
        }
        const Term a = expr(*e.kids[0], st);
        const Term b = expr(*e.kids[1], st);
        if (a == nullptr || b == nullptr) {
            return nullptr;
        }
        if (a->sort == Sort::Bool || b->sort == Sort::Bool) {
            if (a->sort != b->sort) {
                return nullptr;
            }
            if (op == BinOp::Iff || op == BinOp::Eq) {
                return l_->iff(a, b);
            }
            if (op == BinOp::Ne || op == BinOp::BitXor) {
                return l_->negate(l_->iff(a, b));
            }
            if (op == BinOp::BitAnd) {
                return l_->all({a, b});
            }
            return op == BinOp::BitOr ? l_->any({a, b}) : nullptr;
        }
        const auto ra = rep_of_expr(*e.kids[0]);
        const auto rb = rep_of_expr(*e.kids[1]);
        const auto ia = ival(*e.kids[0]);
        const auto ib = ival(*e.kids[1]);
        if (!ra || !rb || !ia || !ib) {
            return bv_unsupported(e, st, "an integer with no bound");
        }
        const bool same = machine(e.kids[0]->type) && machine(e.kids[1]->type) &&
                          ra->width == rb->width && ra->is_signed == rb->is_signed;
        const bool compare = op == BinOp::Eq || op == BinOp::Ne || op == BinOp::Lt ||
                             op == BinOp::Le || op == BinOp::Gt || op == BinOp::Ge;
        if (compare) {
            std::optional<Rep> c = ra;
            if (!same) {
                c = common({*ia, *ib});
            }
            if (!c) {
                return bv_unsupported(e, st, "an integer too wide for bit-vectors");
            }
            const Term x = widen(a, *ra, c->width);
            const Term y = widen(b, *rb, c->width);
            const std::string lt = c->is_signed ? "bvslt" : "bvult";
            const std::string le = c->is_signed ? "bvsle" : "bvule";
            if (op == BinOp::Eq || op == BinOp::Ne) {
                return op == BinOp::Eq ? l_->eq(x, y) : l_->negate(l_->eq(x, y));
            }
            if (op == BinOp::Lt || op == BinOp::Gt) {
                return op == BinOp::Lt ? l_->bv(lt, {x, y}) : l_->bv(lt, {y, x});
            }
            return op == BinOp::Le ? l_->bv(le, {x, y}) : l_->bv(le, {y, x});
        }
        if (op == BinOp::AddWrap || op == BinOp::SubWrap || op == BinOp::MulWrap) {
            if (!same) {
                return nullptr;
            }
            return l_->bv(ring_fn(op), {a, b});
        }
        if (op == BinOp::Add || op == BinOp::Sub || op == BinOp::Mul) {
            return bv_ring(e, st, a, b, *ra, *rb, *ia, *ib);
        }
        if (op == BinOp::Div || op == BinOp::Rem) {
            return bv_division(e, st, a, b, *ra, *rb, *ia, *ib, same);
        }
        if (op == BinOp::BitAnd || op == BinOp::BitOr || op == BinOp::BitXor) {
            const auto c = joint(same, *ra, *ia, *ib, ival(e));
            const auto re = rep_of_expr(e);
            if (!c || !re) {
                return bv_unsupported(e, st, "an integer too wide for bit-vectors");
            }
            std::string fn = "bvxor";
            if (op == BinOp::BitAnd) {
                fn = "bvand";
            } else if (op == BinOp::BitOr) {
                fn = "bvor";
            }
            return fit(l_->bv(fn, {widen(a, *ra, c->width), widen(b, *rb, c->width)}), *c, *re);
        }
        if (op == BinOp::Shl || op == BinOp::Shr) {
            return bv_shift(e, st, a, b, *ra, *rb);
        }
        return bv_unsupported(e, st, "this operator");
    }

    // + - * exactly, in a width holding the operands and the exact result; V0003 in exec code.
    Term bv_ring(const hir::Expr& e, State& st, Term a, Term b, Rep ra, Rep rb, Ival ia, Ival ib) {
        using ast::BinOp;
        const BinOp op = e.binop;
        const auto exact = ring(op, ia, ib);
        const auto c = exact ? common({ia, ib, *exact}) : std::nullopt;
        const auto re = rep_of_expr(e);
        if (!c || !re) {
            return bv_unsupported(e, st, "an integer too wide for bit-vectors");
        }
        const Term v = l_->bv(ring_fn(op), {widen(a, ra, c->width), widen(b, rb, c->width)});
        if (machine(e.type) && e.mode == hir::Mode::Exec) {
            const auto [lo, hi] = bounds(e.type);
            std::string what = "multiplication";
            if (op == BinOp::Add) {
                what = "addition";
            } else if (op == BinOp::Sub) {
                what = "subtraction";
            }
            check(st, Kind::Overflow, e.span, within(v, *c, Ival{lo, hi}),
                  std::string(hir::int_info(ty(e.type).int_kind).name) + " " + what +
                      " may overflow");
        }
        return fit(v, *c, *re);
    }

    // / and %, truncating toward zero as bvsdiv and bvsrem do; V0009 in exec code.
    Term bv_division(const hir::Expr& e, State& st, Term a, Term b, Rep ra, Rep rb, Ival ia,
                     Ival ib, bool same) {
        const auto c = joint(same, ra, ia, ib, ival(e));
        const auto re = rep_of_expr(e);
        if (!c || !re) {
            return bv_unsupported(e, st, "an integer too wide for bit-vectors");
        }
        const Term x = widen(a, ra, c->width);
        const Term y = widen(b, rb, c->width);
        if (e.mode == hir::Mode::Exec && machine(e.type)) { // V0009, as division() says it
            Term ok = l_->negate(l_->eq(y, l_->bv_lit(0, c->width)));
            std::string detail = "the divisor may be zero";
            if (c->is_signed && same) {
                const Int128 min = bounds(e.type).first;
                ok = l_->all({ok, l_->negate(l_->all({l_->eq(x, l_->bv_lit(min, c->width)),
                                                      l_->eq(y, l_->bv_lit(-1, c->width))}))});
                detail += ", or the division may be " +
                          std::string(hir::int_info(ty(e.type).int_kind).name) + ".MIN / -1";
            }
            check(st, Kind::DivisionByZero, e.span, ok, detail);
        }
        const bool div = e.binop == ast::BinOp::Div;
        std::string fn = c->is_signed ? "bvsrem" : "bvurem";
        if (div) {
            fn = c->is_signed ? "bvsdiv" : "bvudiv";
        }
        return fit(l_->bv(fn, {x, y}), *c, *re);
    }

    // << and >> of a machine integer: the bits moved, the amount at its width; V0015 in exec.
    Term bv_shift(const hir::Expr& e, State& st, Term a, Term b, Rep ra, Rep rb) {
        if (!machine(e.type) || !machine(e.kids[0]->type)) {
            return bv_unsupported(e, st, "a shift of an int");
        }
        const unsigned w = ra.width;
        if (e.mode == hir::Mode::Exec) { // V0015, in the amount's own type
            check(st, Kind::Shift, e.span, within(b, rb, Ival{0, w - 1}),
                  "the shift amount may not be below " + std::to_string(w));
        }
        const Term amount =
            rb.width >= w ? l_->bv_extract(b, w - 1, 0) : l_->bv_extend(b, w, false);
        const bool left = e.binop == ast::BinOp::Shl;
        if (left) {
            return l_->bv("bvshl", {a, amount});
        }
        return l_->bv(ra.is_signed ? "bvashr" : "bvlshr", {a, amount});
    }

    // `x as T`: the same value, held as T holds it; V0010 when it may not fit T.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term bv_cast(const hir::Expr& e, State& st) {
        const Term x = expr(*e.kids[0], st);
        if (x == nullptr || x->sort != Sort::Bv) {
            return x;
        }
        const auto rx = rep_of_expr(*e.kids[0]);
        const auto ix = ival(*e.kids[0]);
        const auto re = rep_of_expr(e);
        if (!rx || !ix || !re) {
            return bv_unsupported(e, st, "an integer with no bound");
        }
        if (machine(e.type) && e.mode == hir::Mode::Exec) {
            const auto [lo, hi] = bounds(e.type);
            const auto c = common({*ix, Ival{lo, hi}});
            if (!c) {
                return bv_unsupported(e, st, "an integer too wide for bit-vectors");
            }
            check(st, Kind::Cast, e.span, within(widen(x, *rx, c->width), *c, Ival{lo, hi}),
                  "the value may not fit " + std::string(hir::int_info(ty(e.type).int_kind).name));
        }
        return fit(x, *rx, *re);
    }

    // A loop's measure `now` below `old`, each compared `>= 0`, as `d`'s values are held.
    Term bv_below(const hir::Expr& d, Term now, Term old) {
        const auto r = rep_of_expr(d);
        if (!r || now->sort != Sort::Bv || old->sort != Sort::Bv) {
            return nullptr;
        }
        const Term below = l_->bv(r->is_signed ? "bvslt" : "bvult", {now, old});
        if (!r->is_signed) {
            return below; // never negative
        }
        return l_->all({l_->bv("bvsle", {l_->bv_lit(0, r->width), old}), below});
    }
    // lex_below() of bit-vector measures.
    Term bv_lex_below(const std::vector<const hir::Expr*>& ds, const std::vector<Term>& fresh,
                      const std::vector<Term>& old) {
        const std::size_t n = std::min({fresh.size(), old.size(), ds.size()});
        Term below = l_->truth(false);
        for (std::size_t i = n; i-- > 0;) {
            const Term b = bv_below(*ds[i], fresh[i], old[i]);
            if (b == nullptr) {
                return nullptr;
            }
            below = l_->any({b, l_->all({l_->eq(fresh[i], old[i]), below})});
        }
        return below;
    }

    // ---- Structs, enums and match (KEEL-040)

    // `S { f: v, ... }`: a new handle whose fields are the values. In compiled code its invariant,
    // and each field's refinement, are proven (V0012), then known.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term struct_literal(const hir::Expr& e, State& st) {
        std::vector<Term> values;
        values.reserve(e.kids.size());
        for (const hir::Expr* k : e.kids) {
            values.push_back(expr(*k, st));
        }
        const Term h = fresh("", e.type, true, false); // its parts' ranges are theirs (BUG-0039)
        if (h == nullptr) {
            return constructor(e.type, std::nullopt, values); // inside a quantifier
        }
        const hir::Adt& a = *adt_of(e.type);
        for (std::size_t i = 0; i < values.size() && i < a.fields.size(); ++i) {
            const Term f = field_of(e.type, i, h);
            if (f != nullptr && values[i] != nullptr && f->sort == values[i]->sort) {
                facts_.push_back(l_->eq(f, values[i]));
            }
            if (e.mode == hir::Mode::Exec) {
                require_value(st, field_type(e.type, i), a.fields[i].refinement, values[i],
                              e.kids[i]->span, "in this field", false);
            }
        }
        if (e.mode == hir::Mode::Exec) {
            require_value(st, e.type, DefId(), h, e.span, "when it is built");
        }
        return h;
    }

    // A value built inside a quantifier, where no fresh handle can be one value for every bound
    // variable: a constructor function of its parts (`%Option<u32>.mk.Some(x)`, `%Range.mk(lo,
    // hi)`; a constant for `None`), with one fact per constructor: for every argument, the
    // value's variant number and parts are those (keel-contracts(7) VERIFICATION).
    Term constructor(hir::TypeId t, std::optional<std::size_t> variant,
                     const std::vector<Term>& values) {
        if (std::any_of(values.begin(), values.end(), [](Term v) { return v == nullptr; })) {
            return unknown("a value built from parts the prover cannot represent");
        }
        const hir::Adt& a = *adt_of(t);
        const std::string name =
            prefix(t) + ".mk" +
            (variant ? "." + std::string(names_->str(a.variants[*variant].name)) : "");
        const Term built = l_->app(name, values, Sort::Int);
        if (!constructors_.insert(name).second) {
            return built; // its fact is already known
        }
        std::vector<logic::Binder> xs;
        std::vector<Term> xv;
        for (const Term v : values) {
            xs.push_back(binder("%x"));
            xs.back().sort = v->sort;
            xv.push_back(l_->var(xs.back().name, v->sort));
        }
        const Term h = l_->app(name, xv, Sort::Int);
        std::vector<Term> parts;
        if (variant) {
            parts.push_back(l_->eq(tag_of(t, h), l_->lit(static_cast<Int128>(*variant))));
        }
        for (std::size_t j = 0; j < xv.size(); ++j) {
            const Term p = variant ? payload_of(t, *variant, j, h) : field_of(t, j, h);
            if (p != nullptr && p->sort == xv[j]->sort) {
                parts.push_back(l_->eq(p, xv[j]));
            }
        }
        const Term fact = l_->all(parts);
        facts_.push_back(xs.empty() ? fact : l_->forall(xs, fact, {h}));
        return built;
    }

    // `p.x`: the field, read through references; its struct's invariant and its refinement are
    // known of it (it was proven where it was stored).
    // NOLINTNEXTLINE(misc-no-recursion)
    Term field(const hir::Expr& e, State& st) {
        Term h = nullptr;
        if (const auto p = places_.find(&e); p != places_.end()) {
            h = p->second.first; // a place, already evaluated
        } else {
            h = expr(*e.kids[0], st);
        }
        const hir::Adt* a = adt_of(e.kids[0]->type);
        if (h == nullptr || a == nullptr || e.value >= a->fields.size()) {
            return nullptr;
        }
        const Term v = field_of(e.kids[0]->type, e.value, h);
        if (v == nullptr) {
            return unknown("a field of a type the prover cannot represent yet");
        }
        assume_value(st, field_type(e.kids[0]->type, e.value), a->fields[e.value].refinement, v);
        return v;
    }

    // `Some(x)`, `None`: a new handle of that variant number, with that payload.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term variant(const hir::Expr& e, State& st) {
        std::vector<Term> values;
        values.reserve(e.kids.size());
        for (const hir::Expr* k : e.kids) {
            values.push_back(expr(*k, st));
        }
        const Term h = fresh("", e.type, true, false); // its parts' ranges are theirs (BUG-0039)
        if (h == nullptr) {
            return constructor(e.type, e.value, values); // inside a quantifier
        }
        facts_.push_back(l_->eq(tag_of(e.type, h), l_->lit(static_cast<Int128>(e.value))));
        for (std::size_t j = 0; j < values.size(); ++j) {
            const Term p = payload_of(e.type, e.value, j, h);
            if (p != nullptr && values[j] != nullptr && p->sort == values[j]->sort) {
                facts_.push_back(l_->eq(p, values[j]));
            }
        }
        return h;
    }

    // Does pattern p match v (of type t)? Binds the pattern's variables in `in`. Null when the
    // test cannot be represented.
    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    Term matches(const hir::Pattern& p, hir::TypeId t, Term v, State& in) {
        if (v == nullptr) {
            return p.kind == hir::PatternKind::Wildcard ? l_->truth(true) : nullptr;
        }
        const auto number = [&](std::uint64_t n, bool negative) {
            const auto x = static_cast<Int128>(n);
            return l_->lit(negative ? -x : x);
        };
        switch (p.kind) {
        case hir::PatternKind::Wildcard:
            return l_->truth(true);
        case hir::PatternKind::Binding:
            in.env[p.local] = v;
            return l_->truth(true);
        case hir::PatternKind::Literal:
            if (v->sort == Sort::Bool) {
                return p.value != 0 ? v : l_->negate(v);
            }
            return l_->eq(v, number(p.value, p.negative));
        case hir::PatternKind::Range: {
            const Term hi = number(p.hi, p.hi_negative);
            return l_->all({l_->le(number(p.value, p.negative), v),
                            p.inclusive ? l_->le(v, hi) : l_->lt(v, hi)});
        }
        case hir::PatternKind::Variant: {
            std::vector<Term> parts{l_->eq(tag_of(t, v), l_->lit(static_cast<Int128>(p.index)))};
            for (std::size_t j = 0; j < p.kids.size(); ++j) {
                const Term sub = matches(*p.kids[j], payload_type(t, p.index, j),
                                         payload_of(t, p.index, j, v), in);
                if (sub == nullptr) {
                    return nullptr;
                }
                parts.push_back(sub);
            }
            return l_->all(parts);
        }
        case hir::PatternKind::Struct: {
            std::vector<Term> parts;
            for (std::size_t i = 0; i < p.kids.size(); ++i) {
                const Term sub = matches(*p.kids[i], field_type(t, i), field_of(t, i, v), in);
                if (sub == nullptr) {
                    return nullptr;
                }
                parts.push_back(sub);
            }
            return l_->all(parts);
        }
        }
        return nullptr;
    }

    // The pattern's variables, as bound variables while its arm is proven: old() keeps them.
    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    void walk_bindings(const hir::Pattern& p) {
        if (p.kind == hir::PatternKind::Binding) {
            bound_.push_back(p.local);
        }
        for (const hir::Pattern* k : p.kids) {
            walk_bindings(*k);
        }
    }

    // A match is an `if` chain: arm i runs when its pattern matches, its guard holds, and no
    // earlier arm ran. After the last arm nothing is left: the checker proved the match
    // exhaustive (T0005), so that path is infeasible and ends.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term match(const hir::Expr& e, State& st) {
        const Term subject = expr(*e.kids[0], st);
        const hir::TypeId t = deref(e.kids[0]->type);
        State rest = st;
        std::vector<State> outs;
        std::vector<Term> conds;
        std::vector<Term> values;
        std::vector<std::size_t> starts; // where each arm's body began on its path
        for (const hir::Arm& arm : e.arms) {
            State in = rest;
            const Term test = matches(*arm.pattern, t, subject, in);
            if (test == nullptr) {
                if (e.mode == hir::Mode::Exec) {
                    unsupported(st, e.span, "a match on a value the prover cannot represent yet");
                }
                return unknown("a match on a value the prover cannot represent yet");
            }
            in.path.push_back(test);
            Term taken = test;
            if (arm.guard != nullptr) {
                const Term g = expr(*arm.guard, in);
                if (g == nullptr) {
                    if (e.mode == hir::Mode::Exec) {
                        unsupported(st, arm.guard->span, why_.empty() ? "this guard" : why_);
                    }
                    return unknown("a guard the prover cannot represent");
                }
                in.path.push_back(g);
                taken = l_->all({test, g});
            }
            const std::size_t outer = bound_.size();
            const std::size_t start = in.path.size();
            walk_bindings(*arm.pattern);
            const Term v = expr(*arm.body, in);
            bound_.resize(outer);
            if (!in.done) { // values, conditions and states of the arms that go on, paired
                outs.push_back(std::move(in));
                conds.push_back(taken);
                values.push_back(v);
                starts.push_back(start);
            }
            rest.path.push_back(l_->negate(taken));
        }
        return join_arms(e, st, outs, conds, values, starts);
    }

    // The value and locals after the arms that went on: each a new version picked by the arms'
    // conditions, in order.
    Term join_arms(const hir::Expr& e, State& st, std::vector<State>& outs,
                   const std::vector<Term>& conds, const std::vector<Term>& values,
                   const std::vector<std::size_t>& starts) {
        if (outs.empty()) {
            st.done = true; // every arm returned or panicked
            return nullptr;
        }
        if (outs.size() == 1) { // only one arm goes on: its path is the path
            st = outs[0];
            return values[0];
        }
        std::map<hir::LocalId, Term> joined = st.env;
        for (auto& [id, before] : joined) {
            std::vector<Term> versions;
            bool same = true;
            for (State& o : outs) {
                versions.push_back(o.env[id]);
                same = same && o.env[id] == versions.front();
            }
            if (same) {
                before = versions.front();
                continue;
            }
            before = define(local_name(id), (*m_)[id].type, pick(conds, versions));
        }
        st.env = std::move(joined);
        st.targets = common_targets(outs);
        // What an arm learned (an assert, a lemma's ensures, a callee's) holds after the join
        // when that arm ran: its own test and guard, and no earlier arm's (BUG-0047; an `if`'s
        // branches have done so since KEEL-096).
        // And one of the arms that went on ran: those that returned did not (BUG-0047).
        const std::size_t base = st.path.size();
        std::vector<Term> after;
        std::vector<Term> ran_any;
        bool known = true;
        for (std::size_t i = 0; i < outs.size(); ++i) {
            const std::vector<Term>& p = outs[i].path;
            const auto at = [&](std::size_t k) {
                return p.begin() + static_cast<std::ptrdiff_t>(k);
            };
            if (base > starts[i] || starts[i] > p.size()) {
                known = false;
                continue;
            }
            const Term ran = l_->all(std::vector<Term>(at(base), at(starts[i])));
            ran_any.push_back(ran);
            if (starts[i] < p.size()) {
                after.push_back(
                    l_->implies(ran, l_->all(std::vector<Term>(at(starts[i]), p.end()))));
            }
        }
        if (known) {
            after.push_back(l_->any(ran_any));
        }
        st.path.insert(st.path.end(), after.begin(), after.end());
        return define("", e.type, pick(conds, values));
    }

    // ite(c0, v0, ite(c1, v1, ... vn)); null if any part is unknown.
    Term pick(const std::vector<Term>& conds, const std::vector<Term>& vs) {
        Term acc = vs.back();
        if (acc == nullptr) {
            return nullptr;
        }
        for (std::size_t i = vs.size() - 1; i-- > 0;) {
            if (vs[i] == nullptr || conds[i] == nullptr || vs[i]->sort != acc->sort) {
                return nullptr;
            }
            acc = l_->ite(conds[i], vs[i], acc);
        }
        return acc;
    }

    // ---- seq, set and map (std.spec(3), KEEL-096)

    // A sequence built in a spec is a term of what it is built from (`%slice(a, i, j)`,
    // `%push(s, v)`), so two writings of `a[i..j]` are one value, as they are in mathematics; its
    // defining facts are stated once per term. Inside a quantifier they are stated for every value
    // of the enclosing binders the term mentions, triggered by the term (KEEL-128).
    template <typename F>
    Term built(const std::string& fn, const std::vector<Term>& args, hir::TypeId t, F facts) {
        std::string name = fn;
        for (const Term a : args) {
            name += a->sort == Sort::Bool ? ".b" : ".i"; // one function per argument sorts
        }
        const Term u = l_->app(name, args, Sort::Int);
        if (built_.insert(u).second) {
            std::vector<Term> f;
            facts(u, f);
            if (const Term r = range(t, u); r != nullptr) {
                f.push_back(r);
            }
            if (pure_ == 0) {
                facts_.insert(facts_.end(), f.begin(), f.end());
            } else { // KEEL-128: for every value of the binders, triggered by the term itself
                for (const Term x : f) {
                    define_in_quantifier(x, u);
                }
            }
        }
        return u;
    }
    void slice_facts(Term u, Term h, Term lo, Term hi, hir::TypeId seq, std::vector<Term>& f) {
        f.push_back(l_->eq(len_of(u), l_->sub(hi, lo)));
        const logic::Binder k = binder("%k");
        const Term kv = l_->var(k.name, Sort::Int);
        const Term elem = at(u, kv, elem_of(seq));
        const Term in = l_->all({l_->le(l_->lit(0), kv), l_->lt(kv, l_->sub(hi, lo))});
        f.push_back(l_->forall(
            {k}, l_->implies(in, l_->eq(elem, at(h, l_->add({lo, kv}), elem_of(seq)))), {elem}));
    }
    //
    // A seq is an array's handle (`%len`, `%at`); `seq.of(a)` is a's own handle. A set is a handle
    // with membership `%in.<sort>(s, x)` and a size `%card(s)`; a map one with keys
    // `%dom.<sort>(m, k)` and values `%val.<sort>.<sort>(m, k)`. Each operation is a fresh handle
    // defined from its operands, as array writes are; inside a quantifier its value is unknown.

    [[nodiscard]] static std::string sort_tag(Sort s) { return s == Sort::Bool ? "b" : "i"; }
    Term card_of(Term h) { return l_->app("%card", {h}, Sort::Int); }
    Term in_of(hir::TypeId set, Term h, Term x) {
        (void)set;
        return l_->app("%in." + sort_tag(x->sort), {h, x}, Sort::Bool);
    }
    // a == b of two sequences, sets or maps: the same elements (std.spec(3)); null otherwise.
    Term collection_equal(hir::TypeId t, Term a, Term b) {
        const hir::Type c = ty(deref(t));
        if (c.kind == hir::TypeKind::Seq) {
            const logic::Binder j = binder("%j");
            const Term jv = l_->var(j.name, Sort::Int);
            const Term x = at(a, jv, c.params[0]);
            const Term in = l_->all({l_->le(l_->lit(0), jv), l_->lt(jv, len_of(a))});
            const Term same =
                l_->all({l_->eq(len_of(a), len_of(b)),
                         l_->forall({j}, l_->implies(in, l_->eq(x, at(b, jv, c.params[0]))), {x})});
            same_handle(same, a, b); // KEEL-128: equal elements, one value, so f(a) == f(b)
            return same;
        }
        if (c.kind == hir::TypeKind::Set) {
            const auto [v, x] = bound_of(c.params[0], "%x");
            const Term ina = in_of(t, a, x);
            return l_->all({l_->eq(card_of(a), card_of(b)),
                            l_->forall({v}, l_->eq(ina, in_of(t, b, x)), {ina})});
        }
        if (c.kind == hir::TypeKind::Map) {
            const auto [v, k] = bound_of(c.params[0], "%x");
            const Term da = dom_of(t, a, k);
            const Term same = l_->all(
                {l_->eq(card_of(a), card_of(b)), // the same keys: the same count (KEEL-095)
                 l_->forall({v},
                            l_->all({l_->eq(da, dom_of(t, b, k)),
                                     l_->implies(da, l_->eq(val_of(t, a, k), val_of(t, b, k)))}),
                            {da})});
            same_handle(same, a, b); // KEEL-128, as for a seq: values off the keys are not facts
            return same;
        }
        return nullptr;
    }
    Term dom_of(hir::TypeId map, Term h, Term k) {
        (void)map;
        return l_->app("%dom." + sort_tag(k->sort), {h, k}, Sort::Bool);
    }
    Term val_of(hir::TypeId map, Term h, Term k) {
        const Sort v = sort_of(ty(deref(map)).params[1]).value_or(Sort::Int);
        return l_->app("%val." + sort_tag(k->sort) + sort_tag(v), {h, k}, v);
    }
    // A bound variable of the sort of type t's values.
    std::pair<logic::Binder, Term> bound_of(hir::TypeId t, std::string_view stem) {
        logic::Binder b = binder(stem);
        b.sort = sort_of(t).value_or(Sort::Int);
        return {b, l_->var(b.name, b.sort)};
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Term spec_op(const hir::Expr& e, State& st) {
        std::vector<Term> k;
        k.reserve(e.kids.size());
        for (const hir::Expr* x : e.kids) {
            k.push_back(expr(*x, st));
        }
        if (std::any_of(k.begin(), k.end(), [](Term t) { return t == nullptr; })) {
            return nullptr;
        }
        const auto op = static_cast<hir::SpecOp>(e.value);
        switch (op) {
        case hir::SpecOp::SeqOf:
            return k[0]; // the array's or slice's own handle: its length and elements
        case hir::SpecOp::SetContains:
            return in_of(e.kids[0]->type, k[0], k[1]);
        case hir::SpecOp::MapContains:
            return dom_of(e.kids[0]->type, k[0], k[1]);
        case hir::SpecOp::SetSubset: {
            const auto [b, x] = bound_of(ty(deref(e.kids[0]->type)).params[0], "%x");
            const Term in_s = in_of(e.kids[0]->type, k[0], x);
            return l_->forall({b}, l_->implies(in_s, in_of(e.kids[1]->type, k[1], x)), {in_s});
        }
        case hir::SpecOp::SeqUpdate:
            return built("%update", {k[0], k[1], k[2]}, e.type,
                         [&](Term u, std::vector<Term>& f) { update_facts(u, k, e.type, f); });
        case hir::SpecOp::SeqPush:
        case hir::SpecOp::SeqConcat:
        case hir::SpecOp::SeqEmpty:
            return seq_built(e, op, k);
        case hir::SpecOp::SetInsert:
        case hir::SpecOp::SetRemove:
        case hir::SpecOp::SetEmpty:
        case hir::SpecOp::MapKeys:
            return set_built(e, op, k);
        case hir::SpecOp::MapInsert:
        case hir::SpecOp::MapRemove:
        case hir::SpecOp::MapEmpty:
            return map_built(e, op, k);
        }
        return nullptr;
    }

    void update_facts(Term u, const std::vector<Term>& k, hir::TypeId t, std::vector<Term>& f) {
        const hir::TypeId elem = elem_of(deref(t));
        f.push_back(l_->eq(len_of(u), len_of(k[0])));
        f.push_back(l_->eq(at(u, k[1], elem), k[2]));
        const logic::Binder j = binder("%j");
        const Term jv = l_->var(j.name, Sort::Int);
        const Term x = at(u, jv, elem);
        const Term in = l_->all(
            {l_->le(l_->lit(0), jv), l_->lt(jv, len_of(k[0])), l_->negate(l_->eq(jv, k[1]))});
        f.push_back(l_->forall({j}, l_->implies(in, l_->eq(x, at(k[0], jv, elem))), {x}));
    }

    // s + t, s.push(v), seq.empty(): a sequence of those elements, one term per operands.
    Term seq_built(const hir::Expr& e, hir::SpecOp op, const std::vector<Term>& k) {
        std::string fn = "%concat";
        if (op == hir::SpecOp::SeqEmpty) {
            fn = "%empty";
        } else if (op == hir::SpecOp::SeqPush) {
            fn = "%push";
        }
        return built(fn, k, e.type,
                     [&](Term u, std::vector<Term>& f) { seq_facts(e, op, k, u, f); });
    }
    void seq_facts(const hir::Expr& e, hir::SpecOp op, const std::vector<Term>& k, Term u,
                   std::vector<Term>& facts) {
        const std::size_t before = facts_.size();
        seq_facts_into(e, op, k, u);
        facts.insert(facts.end(), facts_.begin() + static_cast<std::ptrdiff_t>(before),
                     facts_.end());
        facts_.resize(before);
    }
    void seq_facts_into(const hir::Expr& e, hir::SpecOp op, const std::vector<Term>& k, Term u) {
        const hir::TypeId elem = elem_of(deref(e.type));
        if (op == hir::SpecOp::SeqEmpty) {
            facts_.push_back(l_->eq(len_of(u), l_->lit(0)));
            return;
        }
        const Term n = len_of(k[0]);
        const logic::Binder j = binder("%j");
        const Term jv = l_->var(j.name, Sort::Int);
        const Term first = at(u, jv, elem);
        facts_.push_back(l_->forall({j},
                                    l_->implies(l_->all({l_->le(l_->lit(0), jv), l_->lt(jv, n)}),
                                                l_->eq(first, at(k[0], jv, elem))),
                                    {first}));
        if (op == hir::SpecOp::SeqPush) {
            facts_.push_back(l_->eq(len_of(u), l_->add({n, l_->lit(1)})));
            facts_.push_back(l_->eq(at(u, n, elem), k[1]));
            return;
        }
        const Term m = len_of(k[1]); // s + t: t's elements after s's
        facts_.push_back(l_->eq(len_of(u), l_->add({n, m})));
        const logic::Binder i = binder("%j");
        const Term iv = l_->var(i.name, Sort::Int);
        const Term second = at(k[1], iv, elem);
        facts_.push_back(l_->forall({i},
                                    l_->implies(l_->all({l_->le(l_->lit(0), iv), l_->lt(iv, m)}),
                                                l_->eq(at(u, l_->add({n, iv}), elem), second)),
                                    {second}));
    }

    // s.insert(x), s.remove(x), set.empty(), m.keys(): membership defined from the operands, and
    // the size where it follows (an insert of a new element adds one).
    Term set_built(const hir::Expr& e, hir::SpecOp op, const std::vector<Term>& k) {
        const Term u = fresh("", e.type);
        if (u == nullptr) {
            return unknown("a set built inside a quantifier");
        }
        const auto [b, y] = bound_of(ty(deref(e.type)).params[0], "%y");
        const Term in_u = in_of(e.type, u, y);
        Term member = l_->truth(false); // set.empty()
        switch (op) {
        case hir::SpecOp::SetInsert:
            member = l_->any({in_of(e.type, k[0], y), l_->eq(y, k[1])});
            facts_.push_back(
                l_->eq(card_of(u), l_->add({card_of(k[0]), l_->ite(in_of(e.type, k[0], k[1]),
                                                                   l_->lit(0), l_->lit(1))})));
            break;
        case hir::SpecOp::SetRemove:
            member = l_->all({in_of(e.type, k[0], y), l_->negate(l_->eq(y, k[1]))});
            facts_.push_back(
                l_->eq(card_of(u), l_->sub(card_of(k[0]), l_->ite(in_of(e.type, k[0], k[1]),
                                                                  l_->lit(1), l_->lit(0)))));
            break;
        case hir::SpecOp::MapKeys:
            member = dom_of(e.kids[0]->type, k[0], y);
            break;
        case hir::SpecOp::SetEmpty:
            facts_.push_back(l_->eq(card_of(u), l_->lit(0)));
            break;
        case hir::SpecOp::SeqUpdate:
        case hir::SpecOp::SeqPush:
        case hir::SpecOp::SeqConcat:
        case hir::SpecOp::SeqEmpty:
        case hir::SpecOp::SeqOf:
        case hir::SpecOp::SetContains:
        case hir::SpecOp::SetSubset:
        case hir::SpecOp::MapContains:
        case hir::SpecOp::MapInsert:
        case hir::SpecOp::MapRemove:
        case hir::SpecOp::MapEmpty:
            return nullptr;
        }
        facts_.push_back(l_->forall({b}, l_->eq(in_u, member), {in_u}));
        return u;
    }

    // m.insert(k, v), m.remove(k), map.empty(): keys and values defined from the operands.
    Term map_built(const hir::Expr& e, hir::SpecOp op, const std::vector<Term>& k) {
        const Term u = fresh("", e.type);
        if (u == nullptr) {
            return unknown("a map built inside a quantifier");
        }
        const auto [b, j] = bound_of(ty(deref(e.type)).params[0], "%y");
        const Term dom_u = dom_of(e.type, u, j);
        const Term val_u = val_of(e.type, u, j);
        if (op == hir::SpecOp::MapEmpty) {
            facts_.push_back(l_->forall({b}, l_->negate(dom_u), {dom_u}));
            facts_.push_back(l_->eq(card_of(u), l_->lit(0)));
            return u;
        }
        const Term same = l_->eq(j, k[1]);
        // the key count (KEEL-095): one more for a new key, one fewer for a removed one
        const Term had = dom_of(e.type, k[0], k[1]);
        if (op == hir::SpecOp::MapInsert) {
            facts_.push_back(
                l_->eq(card_of(u), l_->add({card_of(k[0]), l_->ite(had, l_->lit(0), l_->lit(1))})));
            facts_.push_back(
                l_->forall({b}, l_->eq(dom_u, l_->any({dom_of(e.type, k[0], j), same})), {dom_u}));
            facts_.push_back(l_->forall(
                {b},
                l_->implies(dom_u, l_->eq(val_u, l_->ite(same, k[2], val_of(e.type, k[0], j)))),
                {val_u}));
            return u;
        }
        facts_.push_back(l_->forall(
            {b}, l_->eq(dom_u, l_->all({dom_of(e.type, k[0], j), l_->negate(same)})), {dom_u}));
        facts_.push_back(
            l_->forall({b}, l_->implies(dom_u, l_->eq(val_u, val_of(e.type, k[0], j))), {val_u}));
        facts_.push_back(
            l_->eq(card_of(u), l_->sub(card_of(k[0]), l_->ite(had, l_->lit(1), l_->lit(0)))));
        return u;
    }

    // ---- Arrays and slices (KEEL-037)

    // V0004 in compiled code: `goal` (an index or a slicing within its sequence) proven here.
    void bounds(State& st, const hir::Expr& e, Term goal) {
        if (e.mode == hir::Mode::Exec) {
            check(st, Kind::Bounds, e.span, goal, "");
        }
    }

    // a[i] (an element) or a[lo..hi] / a[lo..=hi] (a slice). In specs an index makes no
    // obligation: out of bounds it is some value nobody knows anything about.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term index(const hir::Expr& e, State& st) {
        if (const auto p = places_.find(&e); p != places_.end()) {
            return at(p->second.first, p->second.second, e.type); // a place, already evaluated
        }
        const Term h = expr(*e.kids[0], st);
        const auto seq = seq_type(e.kids[0]->type);
        const hir::Expr& i = *e.kids[1];
        if (ty(deref(e.kids[0]->type)).kind == hir::TypeKind::Map) { // m[k] (KEEL-096)
            const Term k = expr(i, st);
            return h == nullptr || k == nullptr ? nullptr : val_of(e.kids[0]->type, h, k);
        }
        if (!seq) {
            (void)expr(i, st);
            if (e.mode == hir::Mode::Exec) {
                unsupported(st, e.span, "indexing a `" + m_->types.name(e.kids[0]->type) + "`");
                return define("", e.type, nullptr);
            }
            return unknown("indexing a `" + m_->types.name(e.kids[0]->type) + "`");
        }
        if (ty(i.type).kind == hir::TypeKind::Range) {
            return slicing(e, st, h, *seq);
        }
        const Term k = expr(i, st);
        bounds(st, e,
               h != nullptr && k != nullptr ? l_->all({l_->le(l_->lit(0), k), l_->lt(k, len_of(h))})
                                            : nullptr);
        if (h == nullptr || k == nullptr) {
            return e.mode == hir::Mode::Exec ? define("", e.type, nullptr) : nullptr;
        }
        return at(h, k, elem_of(*seq));
    }

    // a[lo..hi]: a new slice whose element k is a[lo + k]; proven lo <= hi <= a.len.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term slicing(const hir::Expr& e, State& st, Term h, hir::TypeId seq) {
        const hir::Expr& r = *e.kids[1];
        if (r.kind != hir::ExprKind::Binary) {
            return unknown("a slicing whose range is not written `lo..hi`");
        }
        const Term lo = expr(*r.kids[0], st);
        Term hi = expr(*r.kids[1], st);
        if (hi != nullptr && r.binop == ast::BinOp::RangeIncl) {
            hi = l_->add({hi, l_->lit(1)});
        }
        const bool known = h != nullptr && lo != nullptr && hi != nullptr;
        bounds(st, e, known ? l_->all({l_->le(lo, hi), l_->le(hi, len_of(h))}) : nullptr);
        if (ty(seq).kind == hir::TypeKind::Str) {
            return str_slicing(e, st, h, lo, hi, known);
        }
        if (ty(seq).kind == hir::TypeKind::Seq) { // a spec value: one term per base and bounds
            return known ? built("%slice", {h, lo, hi}, e.type,
                                 [&](Term u, std::vector<Term>& f) {
                                     slice_facts(u, h, lo, hi, seq, f);
                                 })
                         : nullptr;
        }
        const Term s = fresh("", e.type);
        if (s != nullptr && known) {
            facts_.push_back(l_->eq(len_of(s), l_->sub(hi, lo)));
            const logic::Binder k = binder("%k");
            const Term kv = l_->var(k.name, Sort::Int);
            const Term elem = at(s, kv, elem_of(seq));
            facts_.push_back(
                l_->forall({k}, l_->eq(elem, at(h, l_->add({lo, kv}), elem_of(seq))), {elem}));
        }
        return s;
    }

    // s[lo..hi] of a str: proven at character boundaries (V0016) in code. Its length and bytes
    // are known where the ends are in bounds and at boundaries: so a spec's slice inside a
    // character is some str, as an index out of bounds is some value, and can contradict nothing
    // (every str is valid UTF-8: a slice that split a character would not be).
    // NOLINTNEXTLINE(misc-no-recursion)
    Term str_slicing(const hir::Expr& e, State& st, Term h, Term lo, Term hi, bool known) {
        if (e.mode == hir::Mode::Exec) {
            check(st, Kind::Boundary, e.span,
                  known ? l_->all({boundary(h, lo), boundary(h, hi)}) : nullptr,
                  "an end may be inside a character");
        }
        const Term s = fresh("", e.type);
        if (s != nullptr && known) {
            const Term ok = l_->all({l_->le(l_->lit(0), lo), l_->le(lo, hi), l_->le(hi, len_of(h)),
                                     boundary(h, lo), boundary(h, hi)});
            const logic::Binder k = binder("%k");
            const Term kv = l_->var(k.name, Sort::Int);
            const Term elem = at(s, kv, m_->types.byte());
            facts_.push_back(l_->implies(
                ok,
                l_->all({l_->eq(len_of(s), l_->sub(hi, lo)),
                         l_->forall({k}, l_->eq(elem, at(h, l_->add({lo, kv}), m_->types.byte())),
                                    {elem})})));
        }
        return s;
    }

    // "text": a new str of its bytes. Its UTF-8 validity is a fact like any str's: the lexer
    // checked the literal (L0003).
    Term string_literal(const hir::Expr& e) {
        const Term h = fresh("", e.type);
        if (h == nullptr) {
            return unknown("a string literal inside a quantifier");
        }
        const std::string bytes = hir::string_bytes(names_->str(e.text));
        facts_.push_back(l_->eq(len_of(h), l_->lit(static_cast<Int128>(bytes.size()))));
        for (std::size_t k = 0; k < bytes.size(); ++k) {
            facts_.push_back(l_->eq(at(h, l_->lit(static_cast<Int128>(k)), m_->types.byte()),
                                    l_->lit(static_cast<unsigned char>(bytes[k]))));
        }
        return h;
    }

    // [a, b, c]: a new array whose element k is the k-th value.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term array(const hir::Expr& e, State& st) {
        std::vector<Term> values;
        values.reserve(e.kids.size());
        for (const hir::Expr* k : e.kids) {
            values.push_back(expr(*k, st));
        }
        const Term h = fresh("", e.type);
        if (h == nullptr) {
            return unknown("an array literal inside a quantifier");
        }
        for (std::size_t k = 0; k < values.size(); ++k) {
            if (values[k] != nullptr) {
                facts_.push_back(
                    l_->eq(at(h, l_->lit(static_cast<Int128>(k)), elem_of(e.type)), values[k]));
            }
        }
        return h;
    }

    // [x; n]: a new array whose every element is x.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term repeat(const hir::Expr& e, State& st) {
        const Term x = expr(*e.kids[0], st);
        const Term h = fresh("", e.type);
        if (h == nullptr) {
            return unknown("an array literal inside a quantifier");
        }
        if (x != nullptr) {
            const logic::Binder j = binder("%j");
            const Term jv = l_->var(j.name, Sort::Int);
            const Term elem = at(h, jv, elem_of(e.type));
            const Term in = l_->all(
                {l_->le(l_->lit(0), jv), l_->lt(jv, l_->lit(static_cast<Int128>(ty(e.type).len)))});
            facts_.push_back(l_->forall({j}, l_->implies(in, l_->eq(elem, x)), {elem}));
        }
        return h;
    }

    // `h` with element `i` set to `v`: a new handle, with the same length and every other element.
    Term update(Term h, Term i, Term v, hir::TypeId seq) {
        const Term u = fresh("", seq);
        if (u == nullptr || h == nullptr || i == nullptr) {
            return u; // nothing known about it but its type
        }
        facts_.push_back(l_->eq(len_of(u), len_of(h)));
        if (v != nullptr) {
            facts_.push_back(l_->eq(at(u, i, elem_of(seq)), v));
        }
        const logic::Binder j = binder("%j");
        const Term jv = l_->var(j.name, Sort::Int);
        const Term elem = at(u, jv, elem_of(seq));
        const Term in =
            l_->all({l_->le(l_->lit(0), jv), l_->lt(jv, len_of(h)), l_->negate(l_->eq(jv, i))});
        facts_.push_back(
            l_->forall({j}, l_->implies(in, l_->eq(elem, at(h, jv, elem_of(seq)))), {elem}));
        return u;
    }

    // The value of an assignment's place, with each indexing in it evaluated once and remembered
    // (for the value's `op=` read, and for the write back). Null for a place behind a reference.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term place(const hir::Expr& p, State& st) {
        if (p.kind == hir::ExprKind::Local) {
            return expr(p, st); // a reference: what it points at (KEEL-040, KEEL-042)
        }
        if (p.kind == hir::ExprKind::Field ||
            (p.kind == hir::ExprKind::Unary && p.unop == ast::UnOp::Deref)) {
            const Term h = place(*p.kids[0], st);
            places_[&p] = {h, nullptr};
            if (p.kind == hir::ExprKind::Unary) {
                return h; // `*p`, p a `&mut` parameter: its target
            }
            return h == nullptr ? nullptr : field_of(p.kids[0]->type, p.value, h);
        }
        if (p.kind != hir::ExprKind::Index) {
            return nullptr;
        }
        const Term h = place(*p.kids[0], st);
        const Term k = expr(*p.kids[1], st);
        bounds(st, p,
               h != nullptr && k != nullptr ? l_->all({l_->le(l_->lit(0), k), l_->lt(k, len_of(h))})
                                            : nullptr);
        places_[&p] = {h, k};
        return h == nullptr || k == nullptr ? nullptr : at(h, k, p.type);
    }

    // keel-trusted(7) INLINE ASSEMBLY: its ins are read, and each out or inout place gets a new,
    // unconstrained value. An asm is trusted-only, so the enclosing block's or fn's rule covers
    // everything else it may change.
    // NOLINTNEXTLINE(misc-no-recursion)
    void asm_expr(const hir::Expr& e, State& st) {
        std::size_t k = 0;
        for (const hir::AsmOperand& op : e.asm_ops) {
            if (op.dir == ast::AsmDir::Clobber) {
                continue;
            }
            const hir::Expr& v = *e.kids[k++];
            if (op.dir == ast::AsmDir::In) {
                (void)expr(v, st);
                continue;
            }
            const hir::Expr* r = root(v);
            if (r == nullptr) {
                unsupported(st, v.span, "an asm output to this place is not proved");
                continue;
            }
            (void)place(v, st);
            write(v, fresh("asm", v.type), st);
            places_.clear();
            // No written_through: an asm is trusted-only, and the trusted block's rule already
            // makes unknown each local a `&mut` reaches (its `&mut` taken, or a `&mut` parameter).
        }
    }

    // Writes `v` to place `p` (evaluated by place()): an element write makes a new handle for its
    // sequence, which is written back to that sequence's own place, out to the local.
    // NOLINTNEXTLINE(misc-no-recursion)
    void write(const hir::Expr& p, Term v, State& st) {
        if (p.kind == hir::ExprKind::Local) {
            // a refined local: the new value must satisfy its `where` (V0012)
            require_value(st, (*m_)[p.local].type, (*m_)[p.local].refinement, v, p.span,
                          "after this assignment", false);
            st.env[p.local] = define(local_name(p.local), (*m_)[p.local].type, v);
            return;
        }
        if (p.kind == hir::ExprKind::Unary) {
            write(*p.kids[0], v, st); // `*p = v`: p's target
            return;
        }
        const auto [h, k] = places_.at(&p);
        const hir::Expr& base = *p.kids[0];
        if (p.kind == hir::ExprKind::Field) {
            write(base, with_field(base, h, p.value, v, st, p.span), st);
            return;
        }
        write(base, update(h, k, v, *seq_type(base.type)), st);
    }

    // The struct value h with field i set to v: a new handle with every other field as before.
    // Its invariant is proven (V0012), unless h is `self` in a `&mut self` method of its struct,
    // which may break it until it returns (keel-contracts(7) VERIFICATION).
    // NOLINTNEXTLINE(misc-no-recursion): through require_value()
    Term with_field(const hir::Expr& base, Term h, std::size_t i, Term v, State& st, Span span) {
        const hir::TypeId t = deref(base.type);
        const hir::Adt& a = *adt_of(t);
        require_value(st, field_type(t, i), a.fields[i].refinement, v, span,
                      "after this assignment", false);
        const Term u = fresh("", t);
        if (u == nullptr || h == nullptr) {
            return u;
        }
        for (std::size_t j = 0; j < a.fields.size(); ++j) {
            const Term fu = field_of(t, j, u);
            const Term other = j == i ? v : field_of(t, j, h);
            if (fu != nullptr && other != nullptr && fu->sort == other->sort) {
                facts_.push_back(l_->eq(fu, other));
            }
        }
        if (!is_self(base)) {
            require_value(st, t, DefId(), u, span, "after this assignment");
        }
        return u;
    }

    // Is e `self`, the first parameter of a `&mut self` method of its own struct?
    [[nodiscard]] bool is_self(const hir::Expr& e) const {
        if (e.kind != hir::ExprKind::Local || fn_->params.empty() ||
            e.local != fn_->params.front() || local_name(e.local) != "self") {
            return false;
        }
        const hir::Type& t = ty((*m_)[e.local].type);
        return t.kind == hir::TypeKind::Ref && t.is_mut;
    }
    // A `&mut` parameter of the function: what it points at is the function's own place.
    [[nodiscard]] bool mut_param(hir::LocalId id) const {
        const hir::Type& t = ty((*m_)[id].type);
        return t.kind == hir::TypeKind::Ref && t.is_mut &&
               std::find(fn_->params.begin(), fn_->params.end(), id) != fn_->params.end();
    }

    // The root local of a place (`a` in `a[i][j]`), if it is a local the function owns.
    [[nodiscard]] static const hir::Expr* root(const hir::Expr& p) {
        const hir::Expr* r = &p;
        while (r->kind == hir::ExprKind::Index || r->kind == hir::ExprKind::Field ||
               (r->kind == hir::ExprKind::Unary && r->unop == ast::UnOp::Deref)) {
            r = r->kids[0];
        }
        return r->kind == hir::ExprKind::Local ? r : nullptr;
    }

    // ---- Quantifiers (KEEL-037)

    // A value a typed binder may be, as parts (KEEL-041): an integer or bool is one bound
    // variable; a struct is a constructor of its fields' shapes, with its invariant; an enum is
    // one shape per variant (and per combination of its payloads' shapes). Every value of the
    // type is one of them, since a value is nothing but its parts, so `exists (e: Event)` tries
    // every variant. None past kShapes cases, or for a type the prover cannot represent.
    struct Shape {
        std::vector<logic::Binder> vars; // the bound variables of all the parts
        std::vector<Term> guard;         // their ranges, and invariants
        std::vector<Term> parts;         // while combining: one value per part (or binder)
        Term value = nullptr;            // the whole value
    };
    static constexpr std::size_t kShapes = 64;

    // forall/exists over a range (`lo <= i < hi`) or typed binders (their type's range). Inside,
    // expressions are terms of the bound variables (pure_: no fresh variable is one value for
    // all of them), and the guard is on the path, so a spec call's requires there is proven
    // under it. Triggers: @trigger, else every function application mentioning every binder.
    // forall/exists over a range (`lo <= i < hi`) or typed binders (their type's range). Inside,
    // expressions are terms of the bound variables (pure_: no fresh variable is one value for
    // all of them), and the guard is on the path, so a spec call's requires there is proven
    // under it. Triggers: @trigger, else every function application mentioning every binder.
    // A struct or enum binder is quantified over its parts, one shape at a time (shapes()).
    // NOLINTNEXTLINE(misc-no-recursion)
    Term quantifier(const hir::Expr& e, State& st) {
        Term lo = nullptr;
        Term hi = nullptr;
        if (e.range != nullptr && e.range->kind == hir::ExprKind::Binary) {
            lo = expr(*e.range->kids[0], st);
            hi = expr(*e.range->kids[1], st);
            if (lo == nullptr || hi == nullptr) {
                return unknown("a quantifier whose range the prover cannot represent");
            }
        }
        // Every combination of the binders' shapes.
        std::vector<Shape> cases{Shape{}};
        for (const hir::LocalId id : e.binders) {
            const hir::TypeId t = (*m_)[id].type;
            auto sh = shapes(t, local_name(id), !e.is_forall);
            if (!sh || cases.size() * sh->size() > kShapes) {
                return unknown("a quantifier over " + m_->types.name(t));
            }
            if (e.range != nullptr) {
                for (Shape& one : *sh) { // a range binder is an integer: its range is the guard
                    one.guard = {l_->le(lo, one.value), e.range->binop == ast::BinOp::RangeIncl
                                                            ? l_->le(one.value, hi)
                                                            : l_->lt(one.value, hi)};
                }
            }
            cases = combine(cases, *sh);
        }
        std::vector<Term> each;
        for (const Shape& c : cases) {
            const Term q = quantified(e, st, c);
            if (q == nullptr) {
                return nullptr;
            }
            each.push_back(q);
        }
        return e.is_forall ? l_->all(each) : l_->any(each);
    }

    // The quantifier for one combination of shapes: binder i is c.parts[i].
    // NOLINTNEXTLINE(misc-no-recursion)
    Term quantified(const hir::Expr& e, const State& st, const Shape& c) {
        State b = st;
        for (std::size_t i = 0; i < e.binders.size(); ++i) {
            b.env[e.binders[i]] = c.parts[i];
        }
        const Term g = l_->all(c.guard);
        b.path.push_back(g);
        ++pure_;
        bound_.insert(bound_.end(), e.binders.begin(), e.binders.end());
        enclosing_.insert(enclosing_.end(), c.vars.begin(), c.vars.end());
        const Term body = expr(*e.kids[0], b);
        const Term trigger = e.trigger != nullptr ? expr(*e.trigger, b) : nullptr;
        enclosing_.resize(enclosing_.size() - c.vars.size());
        bound_.resize(bound_.size() - e.binders.size());
        --pure_;
        if (body == nullptr) {
            return nullptr;
        }
        if (c.vars.empty()) { // every binder was a part-less variant: nothing left to bind
            return e.is_forall ? l_->implies(g, body) : l_->all({g, body});
        }
        std::vector<Term> triggers;
        if (trigger != nullptr && matchable(trigger)) {
            triggers.push_back(trigger);
        } else if (e.trigger == nullptr || trigger != nullptr) {
            // `@trigger(e)` that the logic cannot match on (a `/` is an `if` there): the
            // automatic one instead, rather than a query the solver refuses (KEEL-092)
            triggers = patterns(body, c.vars);
        }
        return e.is_forall ? l_->forall(c.vars, l_->implies(g, body), triggers)
                           : l_->exists(c.vars, l_->all({g, body}), triggers);
    }

    static std::vector<Shape> combine(const std::vector<Shape>& left,
                                      const std::vector<Shape>& right) {
        std::vector<Shape> out;
        for (const Shape& p : left) {
            for (const Shape& q : right) {
                Shape r = p;
                r.vars.insert(r.vars.end(), q.vars.begin(), q.vars.end());
                r.guard.insert(r.guard.end(), q.guard.begin(), q.guard.end());
                r.parts.push_back(q.value);
                out.push_back(std::move(r));
            }
        }
        return out;
    }

    // With `split` false (a `forall`, a law as a fact), a struct or enum is one bound handle with
    // its type's facts and invariant: a fact for every handle applies to every value, whatever
    // terms a proof has for them, which constructor terms alone would not. An `exists` splits,
    // since its witness must exist (KEEL-041, KEEL-025).
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type, which never contains itself
    std::optional<std::vector<Shape>> shapes(hir::TypeId t, const std::string& stem,
                                             bool split = true) {
        const hir::Adt* a = adt_of(t);
        if (a == nullptr || !split) {
            const auto sort = sort_of(t);
            if (!sort) {
                return std::nullopt;
            }
            Shape one;
            one.vars.push_back({"%q" + std::to_string(binders_++) + "_" + stem, *sort});
            one.value = l_->var(one.vars[0].name, *sort);
            if (const Term r = range(t, one.value); r != nullptr) {
                one.guard.push_back(r);
            }
            if (const hir::Predicate* inv = a != nullptr ? invariant_of(t) : nullptr) {
                if (const Term g = predicate(*inv, one.value); g != nullptr) {
                    one.guard.push_back(g);
                }
            }
            return std::vector<Shape>{one};
        }
        std::vector<Shape> out;
        const std::size_t n = a->is_enum ? a->variants.size() : 1;
        for (std::size_t k = 0; k < n; ++k) {
            if (!variant_shapes(t, *a, k, stem, out) || out.size() > kShapes) {
                return std::nullopt;
            }
        }
        return out;
    }

    // The shapes of variant k of enum t (of struct t, k = 0), appended to out; false past kShapes.
    // NOLINTNEXTLINE(misc-no-recursion): through shapes()
    bool variant_shapes(hir::TypeId t, const hir::Adt& a, std::size_t k, const std::string& stem,
                        std::vector<Shape>& out) {
        std::vector<Shape> partial{Shape{}};
        const std::size_t count = a.is_enum ? a.variants[k].payload.size() : a.fields.size();
        for (std::size_t j = 0; j < count; ++j) {
            const hir::TypeId pt = a.is_enum ? payload_type(t, k, j) : field_type(t, j);
            const auto sub = shapes(pt, stem + "." + std::to_string(j));
            if (!sub || partial.size() * sub->size() > kShapes) {
                return false;
            }
            partial = combine(partial, *sub);
        }
        for (Shape& sh : partial) {
            sh.value = constructor(
                deref(t), a.is_enum ? std::optional<std::size_t>(k) : std::nullopt, sh.parts);
            sh.parts.clear();
            if (sh.value == nullptr) {
                return false;
            }
            if (const hir::Predicate* inv = invariant_of(t)) {
                if (const Term g = predicate(*inv, sh.value); g != nullptr) {
                    sh.guard.push_back(g);
                }
            }
            out.push_back(std::move(sh));
        }
        return true;
    }

    // The automatic trigger of a quantifier over `vars` with body `t`. A quantifier's triggers are
    // one *multi-pattern* (every term must match at once), so: the smallest function application
    // that mentions every variable; else the fewest applications that together mention them all;
    // else none, and the solver chooses. A term inside an inner quantifier qualifies only if it
    // does not mention that quantifier's own variables.
    struct Candidate {
        Term term;
        std::set<std::string> covers; // the bound variables it mentions
        std::size_t size;             // how many variables it mentions in all
    };

    // Every function application in `t` mentioning at least one of `vars` and none of an inner
    // quantifier's own variables.
    static std::vector<Candidate> candidates(Term t, const std::vector<logic::Binder>& vars) {
        std::vector<Candidate> found;
        std::vector<std::pair<Term, std::set<std::string>>> todo{{t, {}}};
        std::set<Term> seen;
        while (!todo.empty()) {
            auto [x, inner] = todo.back();
            todo.pop_back();
            if (!seen.insert(x).second) {
                continue;
            }
            for (const logic::Binder& b : x->binders) { // an inner quantifier's own
                inner.insert(b.name);
            }
            if (x->op == logic::Op::App) {
                std::set<std::string> names;
                (void)collect(x, names);
                Candidate c{x, {}, names.size()};
                for (const logic::Binder& v : vars) {
                    if (names.contains(v.name)) {
                        c.covers.insert(v.name);
                    }
                }
                const bool clean =
                    std::none_of(inner.begin(), inner.end(),
                                 [&](const std::string& n) { return names.contains(n); });
                if (clean && !c.covers.empty() && matchable(x)) {
                    found.push_back(std::move(c));
                }
            }
            for (const Term k : x->kids) {
                todo.emplace_back(k, inner);
            }
        }
        return found;
    }

    // Can t be a pattern? SMT-LIB patterns are terms of functions and arithmetic: no `if`, no
    // logic, no quantifier (an unfolded transparent body puts `if`s inside applications).
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the term
    static bool matchable(Term t) {
        switch (t->op) {
        case logic::Op::Lit:
        case logic::Op::Var:
        case logic::Op::App:
        case logic::Op::BvApp:
        case logic::Op::Add:
        case logic::Op::Sub:
        case logic::Op::Mul:
        case logic::Op::Neg:
        case logic::Op::Div:
        case logic::Op::Mod:
            return std::all_of(t->kids.begin(), t->kids.end(), matchable);
        case logic::Op::True:
        case logic::Op::False:
        case logic::Op::Not:
        case logic::Op::And:
        case logic::Op::Or:
        case logic::Op::Implies:
        case logic::Op::Iff:
        case logic::Op::Ite:
        case logic::Op::Eq:
        case logic::Op::Distinct:
        case logic::Op::Lt:
        case logic::Op::Le:
        case logic::Op::Forall:
        case logic::Op::Exists:
            return false;
        }
        return false;
    }

    // The automatic trigger: one multi-pattern (every term must match at once), so the smallest
    // candidate covering every variable; else the fewest covering them together; else none.
    static std::vector<Term> patterns(Term t, const std::vector<logic::Binder>& vars) {
        const std::vector<Candidate> found = candidates(t, vars);
        const Candidate* best = nullptr;
        for (const Candidate& c : found) {
            if (c.covers.size() == vars.size() && (best == nullptr || c.size < best->size)) {
                best = &c;
            }
        }
        if (best != nullptr) {
            return {best->term};
        }
        std::set<std::string> covered;
        std::vector<Term> multi;
        while (covered.size() < vars.size()) { // greedy: the candidate adding the most
            const Candidate* pick = nullptr;
            std::size_t gain = 0;
            for (const Candidate& c : found) {
                const auto g = static_cast<std::size_t>(
                    std::count_if(c.covers.begin(), c.covers.end(),
                                  [&](const std::string& n) { return !covered.contains(n); }));
                if (g > gain) {
                    gain = g;
                    pick = &c;
                }
            }
            if (pick == nullptr) {
                return {};
            }
            multi.push_back(pick->term);
            covered.insert(pick->covers.begin(), pick->covers.end());
        }
        return multi;
    }

    // ---- Calls

    // A pure fn's value at these arguments, when they are all known: the same at every call and
    // in every law about it (KEEL-028).
    Term value_of(const hir::Function& g, const std::vector<Term>& args) {
        if (bv_) {
            return nullptr; // no uninterpreted function takes bit-vectors (KEEL-088)
        }
        const auto sort = sort_of(g.ret);
        const bool all =
            std::none_of(args.begin(), args.end(), [](Term a) { return a == nullptr; });
        return sort && all ? l_->app(uf_name(g), args, *sort) : nullptr;
    }

    // Whether a call of g means g's body here: a spec fn's, or a pure fn's in its own module's
    // contracts and ghost code. std.core's pure functions are the prelude's (keel-modules(7)
    // PRELUDE): their bodies are visible in every module and every call, so `3u8.cmp(&x)` means
    // `if 3 < x { Less } ...` in compiled code too (KEEL-092).
    [[nodiscard]] bool expands(const hir::Function& g, const hir::Expr& e) const {
        const bool core = g.module < m_->modules.size() && m_->modules[g.module] == "std.core";
        return g.mode == hir::Mode::Spec || (g.transparent && core) ||
               (g.transparent && g.module == fn_->module &&
                (e.mode != hir::Mode::Exec || quiet_ > 0));
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Term call(const hir::Expr& e, State& st) {
        std::vector<Term> args;
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            args.push_back(expr(*e.kids[i], st));
        }
        const hir::Expr& callee = *e.kids[0];
        const auto f = callee.kind == hir::ExprKind::Item ? fns_->find(callee.def) : fns_->end();
        if (f == fns_->end()) {
            return builtin_call(e, args, st);
        }
        const hir::Function& g = *f->second;
        // The callee's parameters, bound to the arguments. LocalIds are unique in the module, so
        // they can share the caller's environment.
        State frame = st;
        for (std::size_t i = 0; i < g.params.size() && i < args.size(); ++i) {
            frame.env[g.params[i]] = bv_bind(g.params[i], *e.kids[i + 1], args[i]);
        }
        const std::string gname = g.name.valid() ? std::string(names_->str(g.name)) : "";
        if (unfolding_ == 0 && cycle_->contains(g.def)) {
            recursive_call(e, g, gname, frame, st); // the caller's own calls, not an expansion's
        }
        if (g.mode == hir::Mode::Exec && e.mode == hir::Mode::Exec) {
            call_arguments(e, g, args, st);
            frame.path = st.path;
        }
        for (const hir::Expr* r : g.requires_) {
            const Term pre = in_frame(*r, frame, nullptr);
            check(st, Kind::Precondition, e.span, pre, "`" + gname + "`'s requires", r->span);
            frame.path = st.path;
        }
        if (as_values_ > 0 && g.transparent) { // a law as a fact: about `cmp`'s values, the
            return value_of(g, args);          // terms call sites have (KEEL-028)
        }
        const bool writes = writers_ != nullptr && writers_->contains(g.def);
        const bool expanded = expands(g, e); // never a trusted fn's: it is not transparent
        if (pure_ > 0 && g.transparent && !expanded) { // in a quantifier no fresh name can stand
            return value_of(g, args); // for the result: the call is its value (BUG-0048)
        }
        if (expanded) {
            return expand(g, frame, st, args); // its body (keel-spec(7), keel-functions(7))
        }
        // its result: any value of its type, but for a pure fn the same value at every call of
        // it with these arguments, so its laws and every other fact about it apply (KEEL-028)
        const Term value = g.transparent ? value_of(g, args) : nullptr;
        // (its range is kept: a result is always of its type, which says nothing of the arguments)
        const Term r = define(gname + "()", g.ret, nullptr);
        if (value != nullptr && r != nullptr) {
            facts_.push_back(l_->eq(r, value));
        }
        if (writes && e.mode == hir::Mode::Exec) {
            expose(st); // it may write through a pointer what this function exposed
        }
        State after = frame;
        std::vector<std::pair<const hir::Expr*, Term>> fields; // `&mut s.f` arguments
        mut_arguments(e, g, gname, after, st, fields);
        returned_values(g, r, after, st);
        const auto before = frame.env;
        for (const hir::Expr* q : g.ensures) {
            const Term saved_result = result_;
            auto saved_entry = entry_;
            result_ = r;
            entry_ = before;
            const Term post = expr(*q, after);
            result_ = saved_result;
            entry_ = std::move(saved_entry);
            if (post != nullptr) {
                st.path.push_back(post); // known after the call
            }
        }
        write_fields(fields, st);
        after_call(e, g, st);
        return r;
    }

    // A call of a built-in (keel-functions(7) BUILT-INS), or of what is not in this module.
    Term builtin_call(const hir::Expr& e, const std::vector<Term>& args, State& st) {
        const hir::Expr& callee = *e.kids[0];
        if (bv_ && e.type != hir::TypeId() && sort_of(e.type) == Sort::Bv) {
            return bv_unsupported(e, st, "a call of a built-in");
        }
        const std::string_view name = callee.kind == hir::ExprKind::Item && callee.text.valid()
                                          ? names_->str(callee.text)
                                          : "";
        if (name == "unreachable") {
            // V0014: the claim is that no path gets here, which is the goal `false` here
            check(st, Kind::Unreachable, e.span, l_->truth(false), "");
            st.done = true; // and nothing after it runs
            return nullptr;
        }
        if (name == "panic") {
            st.done = true; // never returns: no path goes on from here (keel-functions(7))
            return nullptr;
        }
        if (name == "expect" && !args.empty()) {
            // a test's run-time check, not an obligation; a failed one stops the test, so after
            // it the condition holds (keel-test(1) Proving)
            if (args[0] != nullptr) {
                st.path.push_back(args[0]);
            }
            return nullptr;
        }
        // Not in this module (std, until KEEL-025): no precondition, any result.
        return define("", e.type, nullptr);
    }

    // What the callee's types promise of what it gives back (KEEL-040): its result, and what
    // each `&mut` parameter points at after the call.
    // NOLINTNEXTLINE(misc-no-recursion): through assume_value()
    void returned_values(const hir::Function& g, Term r, State& after, State& st) {
        assume_value(st, g.ret, g.ret_refinement, r);
        for (const hir::LocalId p : g.params) {
            const hir::Type& pt = ty((*m_)[p].type);
            if (pt.kind == hir::TypeKind::Ref && pt.is_mut) {
                assume_value(st, (*m_)[p].type, DefId(), after.env[p]);
            }
        }
    }

    // V0012 at a call: each argument satisfies its parameter's refinement, and an argument built
    // from `self` while a `&mut self` method may have broken its invariant satisfies it again
    // (the callee assumes it).
    // NOLINTNEXTLINE(misc-no-recursion): through require_value()
    void call_arguments(const hir::Expr& e, const hir::Function& g, const std::vector<Term>& args,
                        State& st) {
        for (std::size_t i = 0; i < g.params.size() && i < args.size(); ++i) {
            const hir::Local& p = (*m_)[g.params[i]];
            const hir::Expr* arg = e.kids[i + 1];
            while (arg->kind == hir::ExprKind::Unary && arg->unop != ast::UnOp::Neg &&
                   arg->unop != ast::UnOp::Not) {
                arg = arg->kids[0]; // &mut self, &*self
            }
            const hir::Expr* rt = root(*arg);
            const bool from_self = rt != nullptr && is_self(*rt) && adt_of(p.type) != nullptr &&
                                   deref((*m_)[rt->local].type) == deref(p.type);
            require_value(st, p.type, p.refinement, args[i], e.kids[i + 1]->span,
                          "when it is passed here", from_self);
        }
    }

    // V0007 at a call into the caller's own cycle of calls: the callee's measure, at the arguments,
    // is below the caller's at its entry (keel-contracts(7) VERIFICATION, Termination).
    // NOLINTNEXTLINE(misc-no-recursion)
    void recursive_call(const hir::Expr& e, const hir::Function& g, const std::string& gname,
                        State& frame, State& st) {
        if (g.decreases.empty() || fn_->decreases.empty()) {
            const hir::Function& missing = g.decreases.empty() ? g : *fn_;
            const std::string who =
                missing.name.valid() ? std::string(names_->str(missing.name)) : "";
            no_measure(st, e.span, "`" + who + "` is recursive and has no `decreases`");
            return;
        }
        std::vector<Term> now;
        now.reserve(g.decreases.size());
        for (const hir::Expr* d : g.decreases) {
            now.push_back(in_frame(*d, frame, nullptr));
        }
        const bool known =
            std::none_of(now.begin(), now.end(), [](Term t) { return t == nullptr; }) &&
            std::none_of(entry_measure_.begin(), entry_measure_.end(),
                         [](Term t) { return t == nullptr; });
        if (diverges()) {
            return;
        }
        Term shrinks = nullptr;
        if (known) {
            shrinks = bv_ ? bv_lex_below(g.decreases, now, entry_measure_)
                          : lex_below(now, entry_measure_);
        }
        check(st, Kind::Termination, e.span, shrinks,
              "`" + gname + "`'s decreases may not shrink here", g.decreases.front()->span,
              "the measure");
        frame.path = st.path;
    }

    // The `&mut s.f` arguments of a call, written back once its ensures are known: the field's old
    // place, then its new value. A path behind another reference makes its root new instead.
    // NOLINTNEXTLINE(misc-no-recursion): through write()
    void write_fields(const std::vector<std::pair<const hir::Expr*, Term>>& fields, State& st) {
        for (const auto& [arg, changed] : fields) {
            if (place(*arg, st) != nullptr) {
                write(*arg, changed, st);
            } else if (const hir::Expr* rt = root(*arg); rt != nullptr) {
                st.env[rt->local] = fresh(local_name(rt->local), (*m_)[rt->local].type);
            }
        }
    }

    // Is p fields of a local (`s.to.y`), with no indexing on the way? Then a `&mut p` argument
    // writes back exactly (KEEL-057).
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] static bool field_path(const hir::Expr& p) {
        if (p.kind == hir::ExprKind::Local) {
            return true;
        }
        return p.kind == hir::ExprKind::Field && field_path(*p.kids[0]);
    }

    // A `&mut x` argument: after the call x is a new value, which is what the callee's ensures say
    // `*p` is (`after` binds p to it; `old(*p)` stays the value before). `&mut s.f` writes that
    // field back, keeping the others, and proves s's invariant again (V0012), as `s.f = v` would.
    // Anything else is forgotten: `&mut a[i]` makes all of `a` new.
    void mut_arguments(const hir::Expr& e, const hir::Function& g, const std::string& gname,
                       State& after, State& st,
                       std::vector<std::pair<const hir::Expr*, Term>>& fields) {
        for (std::size_t i = 0; i < g.params.size() && i + 1 < e.kids.size(); ++i) {
            const hir::Type& pt = ty((*m_)[g.params[i]].type);
            if (pt.kind != hir::TypeKind::Ref || !pt.is_mut) {
                continue;
            }
            const hir::Expr* arg = e.kids[i + 1];
            while (arg->kind == hir::ExprKind::Unary && arg->unop != ast::UnOp::Neg &&
                   arg->unop != ast::UnOp::Not) {
                arg = arg->kids[0]; // &mut x, &mut *p
            }
            const Term changed =
                fresh(gname + "()." + local_name(g.params[i]), (*m_)[g.params[i]].type);
            after.env[g.params[i]] = changed;
            const hir::Expr* rt = root(*arg);
            if (rt == nullptr) {
                continue;
            }
            // passed whole: exactly the callee's value, keeping the local's own type facts (an
            // array passed as `&mut [T]` keeps its n)
            const hir::TypeId lt = (*m_)[rt->local].type;
            if (rt != arg && changed != nullptr && field_path(*arg)) {
                fields.emplace_back(arg, changed); // written once the ensures are known
                continue;
            }
            if (rt == arg && changed != nullptr) {
                if (const Term r2 = range(lt, changed); r2 != nullptr) {
                    facts_.push_back(r2);
                }
                st.env[rt->local] = changed;
                if (ty(lt).kind == hir::TypeKind::Ref && !mut_param(rt->local)) {
                    lent_on_.push_back(rt->local); // `inc(r)`: r's target, after the ensures
                }
            } else {
                st.env[rt->local] = fresh(local_name(rt->local), lt);
            }
        }
    }

    // A callee's clause, with its parameters bound and `result` (if any) its result. old(p) of a
    // parameter is the argument: parameters cannot be assigned.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term in_frame(const hir::Expr& clause, State& frame, Term result) {
        const Term saved_result = result_;
        auto saved_entry = entry_;
        result_ = result;
        entry_ = frame.env;
        const Term v = expr(clause, frame);
        result_ = saved_result;
        entry_ = std::move(saved_entry);
        return v;
    }

    // A spec fn call (or a transparent fn's, in a spec) is a value of one uninterpreted function,
    // the same at every call site, so `f(i)` in an invariant and `f(i + 1)` in the next iteration
    // meet (Q-15). It unfolds: where g's requires hold, it equals g's body at the arguments, in
    // which g's calls are values of g again, unfolded while the depth is below g's fuel (1, or a
    // `reveal`'s). Inside a quantifier an equation cannot be one fact, so the call is the body.
    // keel-spec(7), keel-contracts(7) VERIFICATION.
    // Inside a quantifier: a definition at these arguments, for every value of the enclosing
    // binders it mentions, triggered by the call itself. So `f(x, n)` here and `f(x, n - 1)` from
    // another unfolding meet, as they do outside (BUG-0048). Only the binders are quantified, so
    // the body's own `f(x, n - 1)` cannot match `f(x, n)` again.
    void define_in_quantifier(Term fact, Term app) {
        std::set<std::string> names;
        (void)collect(fact, names);
        std::vector<logic::Binder> over;
        for (const logic::Binder& b : enclosing_) {
            if (names.contains(b.name)) {
                over.push_back(b);
            }
        }
        if (over.empty()) {
            facts_.push_back(fact);
            return;
        }
        std::set<std::string> in_app;
        (void)collect(app, in_app);
        const bool covers = std::all_of(over.begin(), over.end(), [&](const logic::Binder& b) {
            return in_app.contains(b.name);
        });
        // the call as its trigger when it can be one (a struct argument's parts may not be)
        facts_.push_back(l_->forall(
            over, fact, covers && matchable(app) ? std::vector<Term>{app} : patterns(fact, over)));
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Term expand(const hir::Function& g, State& frame, State& st, const std::vector<Term>& args) {
        if (g.trusted && g.mode == hir::Mode::Spec && args.size() == 1) {
            return args[0]; // `v.view()`: a Vec is its seq, a Box its value (std.vec(3))
        }
        const auto sort = sort_of(g.ret);
        const bool all_known =
            std::none_of(args.begin(), args.end(), [](Term a) { return a == nullptr; });
        // in a @bitvector function a spec call is its body, with no function to stand for it
        const Term app = sort && all_known && !bv_ ? l_->app(uf_name(g), args, *sort) : nullptr;
        auto fuel = fuel_.find(g.def);
        if (fuel == fuel_.end() && g.generic.valid()) {
            fuel = fuel_.find(g.generic); // `reveal f` of a generic: its instances (BUG-0048)
        }
        const bool core = g.module < m_->modules.size() && m_->modules[g.module] == "std.core";
        const bool hidden = g.module != fn_->module && !core && fuel == fuel_.end(); // modules(7)
        if (g.body == nullptr || hidden ||
            depth_[g.def] >= (fuel == fuel_.end() ? 1U : fuel->second)) {
            return app; // opaque: a value of g, nothing more
        }
        ++depth_[g.def];
        ++unfolding_;
        quiet_ += g.mode == hir::Mode::Exec ? 1 : 0; // its own proof covers an exec body's safety
        const Term v = in_frame(*g.body, frame, nullptr);
        quiet_ -= g.mode == hir::Mode::Exec ? 1 : 0;
        // The guard: g's requires at the arguments, as terms (proven at the call, not here).
        std::vector<Term> pre;
        bool pre_known = true;
        State guard_frame = frame;
        ++quiet_;
        for (const hir::Expr* r : g.requires_) {
            const Term p = in_frame(*r, guard_frame, nullptr);
            pre_known = pre_known && p != nullptr;
            pre.push_back(p);
        }
        --quiet_;
        --depth_[g.def];
        --unfolding_;
        st.path = frame.path; // what the expansion proved (its own spec calls' requires)
        if (bv_ && v == nullptr && why_.empty()) {
            why_ = "`" + std::string(names_->str(g.name)) +
                   "` is recursive or not visible here, so it cannot be expanded in bit-vectors";
        }
        if (v == nullptr || app == nullptr || !pre_known || v->sort != app->sort) {
            return v;
        }
        const Term def = l_->eq(app, v);
        const Term fact = pre.empty() ? def : l_->implies(l_->all(pre), def);
        if (pure_ > 0) {
            define_in_quantifier(fact, app);
            return app;
        }
        facts_.push_back(fact);
        return app;
    }
    // The function's name in the logic: a method's is qualified by its type (`Ring.is_empty`).
    [[nodiscard]] std::string uf_name(const hir::Function& g) const {
        std::string name(names_->str(g.name));
        if (!g.params.empty() && local_name(g.params.front()) == "self") {
            name = m_->types.name(deref((*m_)[g.params.front()].type)) + "." + name;
        }
        return qualified(g.module) + name + g.instance;
    }

    // keel-modules(7): every law of a module f's module `use`s is a fact in f's proof: for every
    // value of its parameters (their shapes), its rule. It was proven in its own module.
    void imported_laws(const hir::Function& f) {
        if (f.module >= m_->imports.size()) {
            return;
        }
        const std::vector<std::uint32_t>& uses = m_->imports[f.module];
        for (const auto& [def, law] : *fns_) {
            // std.core is every module's through the prelude (keel-modules(7) PRELUDE): its laws
            // are facts everywhere, though it is proven only where it is imported (KEEL-092)
            const bool prelude = law->module < m_->modules.size() &&
                                 m_->modules[law->module] == "std.core" && law->module != f.module;
            if (!law->is_law || !law->is_pub || law->ensures.empty() ||
                (!prelude && !std::binary_search(uses.begin(), uses.end(), law->module))) {
                continue;
            }
            const std::size_t before = facts_.size();
            ++as_values_; // its calls are the values call sites see, as for a trait's (BUG-0045)
            const Term fact = law_fact(*law);
            --as_values_;
            bundle(fact, before);
        }
    }
    // keel-generics(7) TRAITS: every trait's law for every impl's type is a fact in every proof
    // but its own. Each is proven for its impl (T0020 otherwise), so generic code at that type
    // may rely on it (KEEL-028).
    void trait_laws(const hir::Function& f) {
        for (const auto& [def, law] : *fns_) {
            if (law->trait_law.empty() || law == &f || law->ensures.empty()) {
                continue;
            }
            const std::size_t before = facts_.size();
            ++as_values_;
            const Term fact = law_fact(*law);
            --as_values_;
            bundle(fact, before);
        }
    }
    // A law's fact, with what stating it added to facts_, kept apart: an obligation assumes it
    // only when the functions it is about are reachable from the obligation (relevant()). A law
    // about `u8.cmp` has nothing to say about `a * b`, and its quantifier would cost the solver
    // its decision procedure for nonlinear arithmetic. Leaving out a fact is always sound.
    void bundle(Term fact, std::size_t before) {
        Bundle b;
        b.facts.assign(facts_.begin() + static_cast<std::ptrdiff_t>(before), facts_.end());
        facts_.resize(before);
        if (fact != nullptr) {
            b.facts.push_back(fact);
        }
        for (const Term t : b.facts) {
            (void)apps(t, b.apps);
        }
        if (!b.facts.empty()) {
            laws_.push_back(std::move(b));
        }
    }

    // The uninterpreted functions t applies.
    static bool apps(Term t, std::set<std::string>& names) {
        bool grew = false;
        std::vector<Term> todo{t};
        while (!todo.empty()) {
            const Term x = todo.back();
            todo.pop_back();
            if (x->op == logic::Op::App && names.insert(x->name).second) {
                grew = true;
            }
            todo.insert(todo.end(), x->kids.begin(), x->kids.end());
        }
        return grew;
    }

    // What an obligation with this path and goal assumes: every fact, then the laws whose
    // functions it reaches (through the facts, the path, the goal and the laws taken), then the
    // path. Sets the obligation's path range.
    void relevant(Obligation& o, const State& st, Term goal) const {
        std::set<std::string> reach;
        for (const Term t : facts_) {
            (void)apps(t, reach);
        }
        for (const Term t : st.path) {
            (void)apps(t, reach);
        }
        (void)apps(goal, reach);
        std::vector<bool> taken(laws_.size(), false);
        for (bool grew = true; grew;) {
            grew = false;
            for (std::size_t i = 0; i < laws_.size(); ++i) {
                if (taken[i] ||
                    std::none_of(laws_[i].apps.begin(), laws_[i].apps.end(),
                                 [&](const std::string& a) { return reach.contains(a); })) {
                    continue;
                }
                taken[i] = true;
                grew = true;
                reach.insert(laws_[i].apps.begin(), laws_[i].apps.end());
            }
        }
        o.query.assumptions = facts_;
        for (std::size_t i = 0; i < laws_.size(); ++i) {
            if (taken[i]) {
                o.query.assumptions.insert(o.query.assumptions.end(), laws_[i].facts.begin(),
                                           laws_[i].facts.end());
            }
        }
        o.path_from = o.query.assumptions.size();
        o.query.assumptions.insert(o.query.assumptions.end(), st.path.begin(), st.path.end());
        o.path_to = o.query.assumptions.size();
    }

    Term law_fact(const hir::Function& law) {
        std::vector<Shape> cases{Shape{}};
        for (const hir::LocalId p : law.params) {
            auto sh = shapes((*m_)[p].type, local_name(p), false);
            if (!sh || cases.size() * sh->size() > kShapes) {
                return nullptr; // a law the prover cannot state: not known, which is safe
            }
            cases = combine(cases, *sh);
        }
        std::vector<Term> each;
        for (const Shape& c : cases) {
            State b;
            for (std::size_t i = 0; i < law.params.size(); ++i) {
                b.env[law.params[i]] = c.parts[i];
            }
            b.path = c.guard;
            ++pure_;
            ++quiet_; // a fact: what its rule needs was proven with the law, nothing is proven here
            bound_.insert(bound_.end(), law.params.begin(), law.params.end());
            enclosing_.insert(enclosing_.end(), c.vars.begin(), c.vars.end());
            const Term rule = expr(*law.ensures.front(), b);
            enclosing_.resize(enclosing_.size() - c.vars.size());
            bound_.resize(bound_.size() - law.params.size());
            --quiet_;
            --pure_;
            if (rule == nullptr) {
                return nullptr;
            }
            const Term g = l_->all(c.guard);
            each.push_back(c.vars.empty()
                               ? l_->implies(g, rule)
                               : l_->forall(c.vars, l_->implies(g, rule), patterns(rule, c.vars)));
        }
        return l_->all(each);
    }

    // ---- Control

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Term if_expr(const hir::Expr& e, State& st) {
        const Term c = expr(*e.kids[0], st);
        State then_st = st;
        State else_st = st;
        if (c != nullptr) {
            then_st.path.push_back(c);
            else_st.path.push_back(l_->negate(c));
        }
        const Term v1 = expr(*e.kids[1], then_st);
        const Term v2 = e.kids.size() > 2 ? expr(*e.kids[2], else_st) : nullptr;
        if (then_st.done && else_st.done) {
            st.done = true;
            return nullptr;
        }
        if (then_st.done || else_st.done) { // only one side goes on: its path is the path
            st = then_st.done ? else_st : then_st;
            return then_st.done ? v2 : v1;
        }
        // Both go on: a local either side changed is a new version, picked by the condition.
        std::map<hir::LocalId, Term> joined = st.env;
        for (auto& [id, before] : joined) {
            const Term t1 = then_st.env[id];
            const Term t2 = else_st.env[id];
            if (t1 == t2) {
                before = t1;
                continue;
            }
            const bool pickable = c != nullptr && t1 != nullptr && t2 != nullptr;
            before =
                define(local_name(id), (*m_)[id].type, pickable ? l_->ite(c, t1, t2) : nullptr);
        }
        st.env = std::move(joined);
        st.targets = common_targets(std::vector<State>{then_st, else_st});
        // What a branch learned (an assert, a lemma's ensures, a callee's) holds after the join
        // under that branch's condition: `c ==> learned` (KEEL-096: an induction step's
        // hypothesis is learned in a branch).
        if (c != nullptr) {
            const std::size_t before = st.path.size() + 1; // after the branch's own condition
            const auto learned = [&](const State& b) {
                return std::vector<Term>(b.path.begin() + static_cast<std::ptrdiff_t>(before),
                                         b.path.end());
            };
            if (const auto t = learned(then_st); !t.empty()) {
                st.path.push_back(l_->implies(c, l_->all(t)));
            }
            if (const auto f = learned(else_st); !f.empty()) {
                st.path.push_back(l_->implies(l_->negate(c), l_->all(f)));
            }
        }
        if (bv_ && v1 != nullptr && v2 != nullptr && v1->sort == Sort::Bv && e.kids.size() >= 3) {
            const auto r = rep_of_expr(e);
            const auto r1 = rep_of_expr(*e.kids[1]);
            const auto r2 = rep_of_expr(*e.kids[2]);
            if (!r || !r1 || !r2) {
                return nullptr;
            }
            return define("", e.type, l_->ite(c, fit(v1, *r1, *r), fit(v2, *r2, *r)));
        }
        if (c == nullptr || v1 == nullptr || v2 == nullptr || v1->sort != v2->sort) {
            return define("", e.type, nullptr);
        }
        return define("", e.type, l_->ite(c, v1, v2));
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Term block(const hir::Expr& e, State& st) {
        if (e.trusted) {
            trusted_block(e, st);
            return nullptr;
        }
        for (const hir::Stmt* s : e.stmts) {
            stmt(*s, st);
            if (st.done) {
                return nullptr;
            }
        }
        return e.kids.empty() ? nullptr : expr(*e.kids[0], st);
    }

    // The locals a raw pointer may reach (keel-trusted(7) WHAT A POINTER MAY WRITE): each whose
    // `&mut` the function takes. A pointer borrows nothing, so it may outlive the borrow it was
    // made from, and trusted code may write through it at any later point.
    // NOLINTNEXTLINE(misc-no-recursion)
    void exposed(const hir::Expr* e) {
        if (e == nullptr) {
            return;
        }
        if (e->kind == hir::ExprKind::Unary && e->unop == ast::UnOp::RefMut) {
            if (const hir::Expr* r = root(*e->kids[0]); r != nullptr) {
                exposed_.insert(r->local);
            }
        }
        for (const hir::Expr* k : e->kids) {
            exposed(k);
        }
        for (const hir::Stmt* t : e->stmts) {
            exposed(t->place);
            exposed(t->value);
            exposed(t->body);
        }
    }

    // After trusted code runs, each exposed local is a new, unconstrained value of its type.
    void expose(State& st) {
        for (const hir::LocalId id : exposed_) {
            if (const auto it = st.env.find(id); it != st.env.end()) {
                it->second = fresh(local_name(id), (*m_)[id].type);
            }
        }
    }

    // keel-trusted(7): a trusted block's body is walked for what it writes, with nothing proven
    // and nothing it learned kept. After it, each local it changed is a new, unknown value of its
    // type, and then each of its `assume`s holds, of those values.
    // NOLINTNEXTLINE(misc-no-recursion)
    void trusted_block(const hir::Expr& e, State& st) {
        const std::map<hir::LocalId, Term> before = st.env;
        const std::vector<Term> path = st.path;
        std::vector<const hir::Stmt*> assumes;
        ++trusted_;
        assumes_.swap(assumes);
        for (const hir::Stmt* s : e.stmts) {
            stmt(*s, st);
            if (st.done) {
                break;
            }
        }
        if (!st.done && !e.kids.empty()) {
            (void)expr(*e.kids[0], st); // its tail, `trusted { f(x) }`, runs too (BUG-0052)
        }
        assumes_.swap(assumes);
        --trusted_;
        if (st.done) {
            return; // it always returns: the rest of the function is not reached this way
        }
        st.path = path;
        for (auto& [id, t] : st.env) {
            const auto was = before.find(id);
            if (was != before.end() && was->second != t) {
                t = fresh(local_name(id), (*m_)[id].type);
            }
        }
        expose(st); // and what it may have written through a pointer
        for (const hir::Stmt* a : assumes) {
            if (const Term p = expr(*a->value, st); p != nullptr) {
                st.path.push_back(p);
            }
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    void stmt(const hir::Stmt& s, State& st) {
        switch (s.kind) {
        case hir::StmtKind::Assume:
            if (trusted_ > 0) {
                assumes_.push_back(&s); // believed after the block (trusted_block)
            }
            return;
        case hir::StmtKind::Let: {
            if (bv_ && !machine((*m_)[s.local].type)) {
                if (const auto iv = ival(*s.value)) {
                    int_ivals_[s.local] = *iv; // keel-proving(7): an int local's values
                }
            }
            const Term v = expr(*s.value, st);
            require_value(st, (*m_)[s.local].type, (*m_)[s.local].refinement, v, s.value->span,
                          "here", false); // `let p: Port = e`
            st.env[s.local] = define(local_name(s.local), (*m_)[s.local].type, v);
            borrow(s.local, *s.value, st);
            return;
        }
        case hir::StmtKind::Assign: {
            const hir::Expr* r = root(*s.place);
            if (r == nullptr) {
                (void)expr(*s.value, st);
                unsupported(st, s.span, "an assignment to this place is not proved");
                return;
            }
            (void)place(*s.place, st); // the place first, once (`a[f()] += 1` calls f once)
            const Term v = expr(*s.value, st);
            write(*s.place, v, st);
            places_.clear();
            if (s.place->kind == hir::ExprKind::Local) {
                borrow(r->local, *s.value, st); // `r = &mut m`: what r borrows now
            } else {
                written_through(r->local, st); // `*r = v`, `r.f = v`: what r borrows changes too
            }
            return;
        }
        case hir::StmtKind::Expr:
            (void)expr(*s.value, st);
            return;
        case hir::StmtKind::Return: {
            const Term v = s.value != nullptr ? expr(*s.value, st) : nullptr;
            postconditions(st, v, s.span);
            st.done = true;
            return;
        }
        case hir::StmtKind::Assert: {
            const Term g = expr(*s.value, st);
            check(st, Kind::Assertion, s.span, g, "");
            return;
        }
        case hir::StmtKind::While:
            loop(s, st);
            return;
        case hir::StmtKind::Break:
            if (!loops_.empty() && !st.done) {
                loops_.back().exits.push_back(st); // what holds here holds after the loop
            }
            st.done = true;
            return;
        case hir::StmtKind::Continue:
            if (!loops_.empty()) {
                end_of_iteration(st); // the step, then the invariants and the measure
            }
            st.done = true;
            return;
        case hir::StmtKind::Opaque:
            unsupported(st, s.span, "this statement is proved from W3 (structs and fields)");
            return;
        case hir::StmtKind::Drop: // after the proofs: never here (KEEL-073)
            unsupported(st, s.span, "a drop of drop elaboration, which runs after the proofs");
            return;
        }
    }

    // ---- References that borrow (KEEL-042; keel-contracts(7) VERIFICATION)
    //
    // A reference's value is what it points at, as for a `&mut` parameter. A local `r = &mut p`
    // with p a place the prover can name again (a local, its fields, indexes that are locals or
    // literals, through a `&mut` parameter) has p as its target: a write through r writes p back,
    // indexes as they were at the borrow. The borrow checker (KEEL-072) keeps everything else off
    // p while r is in use. Without a target (a reference a call returned, a payload's), a write
    // through r makes every local r may point into new instead: points_, found once per function.

    // The targets every state agrees on.
    static std::map<hir::LocalId, Target> common_targets(const std::vector<State>& states) {
        std::map<hir::LocalId, Target> out;
        if (states.empty()) {
            return out;
        }
        for (const auto& [id, t] : states.front().targets) {
            const bool all = std::all_of(states.begin(), states.end(), [&](const State& x) {
                const auto it = x.targets.find(id);
                return it != x.targets.end() && it->second == t;
            });
            if (all) {
                out.emplace(id, t);
            }
        }
        return out;
    }

    // `let r = &mut p` / `r = &p`: r's target, when p is a place that can be named again.
    // NOLINTNEXTLINE(misc-no-recursion)
    void borrow(hir::LocalId r, const hir::Expr& value, State& st) {
        st.targets.erase(r);
        if (ty((*m_)[r].type).kind != hir::TypeKind::Ref || value.kind != hir::ExprKind::Unary ||
            (value.unop != ast::UnOp::Ref && value.unop != ast::UnOp::RefMut)) {
            return;
        }
        Target t;
        t.place = value.kids[0];
        if (frozen(*t.place, t, st)) {
            st.targets[r] = std::move(t);
        }
    }

    // Can p be named again (and its indexes kept)? Fills t.keys.
    // NOLINTNEXTLINE(misc-no-recursion)
    bool frozen(const hir::Expr& p, Target& t, State& st) {
        if (p.kind == hir::ExprKind::Local) {
            return ty((*m_)[p.local].type).kind != hir::TypeKind::Ref || mut_param(p.local);
        }
        if (p.kind == hir::ExprKind::Field) {
            return frozen(*p.kids[0], t, st);
        }
        if (p.kind == hir::ExprKind::Unary) {
            return p.unop == ast::UnOp::Deref && p.kids[0]->kind == hir::ExprKind::Local &&
                   mut_param(p.kids[0]->local);
        }
        if (p.kind != hir::ExprKind::Index) {
            return false;
        }
        const hir::Expr& k = *p.kids[1];
        if ((k.kind != hir::ExprKind::Local && k.kind != hir::ExprKind::Int) ||
            ty(k.type).kind == hir::TypeKind::Range) {
            return false;
        }
        const Term key = expr(k, st);
        if (key == nullptr || !frozen(*p.kids[0], t, st)) {
            return false;
        }
        t.keys[&p] = key;
        return true;
    }

    // The value at a target's place now, its indexes as they were.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term read_target(const hir::Expr& p, const Target& t, State& st) {
        if (p.kind == hir::ExprKind::Local) {
            return expr(p, st);
        }
        const Term h = read_target(*p.kids[0], t, st);
        if (h == nullptr) {
            return nullptr;
        }
        if (p.kind == hir::ExprKind::Field) {
            return field_of(p.kids[0]->type, p.value, h);
        }
        if (p.kind == hir::ExprKind::Index) {
            return at(h, t.keys.at(&p), elem_of(*seq_type(p.kids[0]->type)));
        }
        return h; // *p, p a `&mut` parameter: its value is what it points at
    }

    // v written to a target's place: its containing values rebuilt around it.
    // NOLINTNEXTLINE(misc-no-recursion)
    void write_target(const hir::Expr& p, Term v, const Target& t, State& st, Span span) {
        if (p.kind == hir::ExprKind::Local) {
            write(p, v, st);
            return;
        }
        const hir::Expr& base = *p.kids[0];
        const Term h = read_target(base, t, st);
        if (p.kind == hir::ExprKind::Field) {
            write_target(base, with_field(base, h, p.value, v, st, span), t, st, span);
        } else if (p.kind == hir::ExprKind::Index) {
            write_target(base,
                         h == nullptr ? nullptr : update(h, t.keys.at(&p), v, *seq_type(base.type)),
                         t, st, span);
        } else {
            write_target(base, v, t, st, span);
        }
    }

    // r's value changed (a write through it, or a call it was lent to): so did what it borrows.
    // NOLINTNEXTLINE(misc-no-recursion)
    void written_through(hir::LocalId r, State& st, Span span = {}) {
        if (ty((*m_)[r].type).kind != hir::TypeKind::Ref || mut_param(r)) {
            return; // a local's own value, or the caller's memory through a parameter
        }
        if (const auto t = st.targets.find(r); t != st.targets.end()) {
            const Target target = t->second;
            write_target(*target.place, st.env[r], target, st, span);
            return;
        }
        forget(points_[r], st);
    }

    // Locals whose values are now unknown: a new version each, with only its type's facts.
    void forget(const std::set<hir::LocalId>& locals, State& st) {
        for (const hir::LocalId l : locals) {
            if (st.env.contains(l)) {
                st.env[l] = fresh(local_name(l), (*m_)[l].type);
                st.targets.erase(l);
            }
        }
    }

    // After a call: references lent as `&mut` arguments write back what they borrow, and any
    // other argument with a `&mut` in it (`Some(&mut v)`) makes what it may point into unknown
    // (BUG-0035).
    // NOLINTNEXTLINE(misc-no-recursion)
    void after_call(const hir::Expr& e, const hir::Function& g, State& st) {
        for (const hir::LocalId r : lent_on_) {
            written_through(r, st, e.span);
        }
        lent_on_.clear();
        for (std::size_t i = 0; i < g.params.size() && i + 1 < e.kids.size(); ++i) {
            const hir::Type& pt = ty((*m_)[g.params[i]].type);
            if ((pt.kind == hir::TypeKind::Ref && pt.is_mut) || !has_mut((*m_)[g.params[i]].type)) {
                continue; // exact (mut_arguments), or nothing can change through it
            }
            std::set<hir::LocalId> into;
            roots(e.kids[i + 1], into);
            forget(into, st);
        }
    }

    // Does a type have a `&mut` in it?
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool has_mut(hir::TypeId t) const {
        const hir::Type& x = ty(t);
        if (x.kind == hir::TypeKind::Ref) {
            return x.is_mut || has_mut(x.params[0]);
        }
        if (x.kind == hir::TypeKind::Array || x.kind == hir::TypeKind::Slice ||
            x.kind == hir::TypeKind::Refined) {
            return has_mut(x.params[0]);
        }
        return x.kind == hir::TypeKind::Adt &&
               std::ranges::any_of(x.params,
                                   // NOLINTNEXTLINE(misc-no-recursion)
                                   [&](hir::TypeId p) { return has_mut(p); });
    }

    // The locals an expression's `&mut`s may point into: each `&mut` place's root, and for a local
    // holding one, itself (its value is what it points at) and what it points into.
    // NOLINTNEXTLINE(misc-no-recursion)
    void roots(const hir::Expr* e, std::set<hir::LocalId>& out) {
        if (e == nullptr || !has_mut(e->type)) {
            return; // only a `&mut` can change what it points at: `a[0]` and `&n` reach nothing
        }
        if (e->kind == hir::ExprKind::Unary && e->unop == ast::UnOp::RefMut) {
            if (const hir::Expr* r = root(*e->kids[0]); r != nullptr) {
                out.insert(r->local);
                const auto& more = points_[r->local];
                out.insert(more.begin(), more.end());
            }
            return;
        }
        if (e->kind == hir::ExprKind::Local) {
            out.insert(e->local); // its value is (or holds) what it points at
            const auto& more = points_[e->local];
            out.insert(more.begin(), more.end());
            return;
        }
        for (const hir::Expr* k : e->kids) {
            roots(k, out);
        }
    }

    // points_: for each local, the locals its value's references may point into. Flow-insensitive,
    // to a fixpoint, over lets, whole assignments and pattern bindings.
    void points_into(const hir::Expr* body) {
        bool changed = true;
        while (changed) {
            changed = false;
            visit_points(body, changed);
        }
    }
    // NOLINTNEXTLINE(misc-no-recursion)
    void visit_points(const hir::Expr* e, bool& changed) {
        if (e == nullptr) {
            return;
        }
        const auto add = [&](hir::LocalId l, const hir::Expr* from) {
            std::set<hir::LocalId> into;
            roots(from, into);
            into.erase(l);
            const std::size_t before = points_[l].size();
            points_[l].insert(into.begin(), into.end());
            changed = changed || points_[l].size() != before;
        };
        for (const hir::Stmt* st : e->stmts) {
            visit_points(st, changed);
        }
        if (e->kind == hir::ExprKind::Match) {
            for (const hir::Arm& arm : e->arms) {
                std::vector<hir::LocalId> bound;
                bindings_of(*arm.pattern, bound);
                for (const hir::LocalId b : bound) {
                    add(b, e->kids[0]);
                }
                visit_points(arm.body, changed);
            }
        }
        for (const hir::Expr* k : e->kids) {
            visit_points(k, changed);
        }
    }
    // NOLINTNEXTLINE(misc-no-recursion)
    void visit_points(const hir::Stmt* st, bool& changed) {
        if (st == nullptr) {
            return;
        }
        std::set<hir::LocalId> into;
        if (st->kind == hir::StmtKind::Let && st->value != nullptr) {
            roots(st->value, into);
            into.erase(st->local);
            const std::size_t before = points_[st->local].size();
            points_[st->local].insert(into.begin(), into.end());
            changed = changed || points_[st->local].size() != before;
        }
        if (st->kind == hir::StmtKind::Assign && st->place != nullptr &&
            st->place->kind == hir::ExprKind::Local) {
            const hir::LocalId l = st->place->local;
            roots(st->value, into);
            into.erase(l);
            const std::size_t before = points_[l].size();
            points_[l].insert(into.begin(), into.end());
            changed = changed || points_[l].size() != before;
        }
        visit_points(st->value, changed);
        visit_points(st->body, changed);
        visit_points(st->step, changed);
    }
    // NOLINTNEXTLINE(misc-no-recursion)
    static void bindings_of(const hir::Pattern& p, std::vector<hir::LocalId>& out) {
        if (p.kind == hir::PatternKind::Binding) {
            out.push_back(p.local);
        }
        for (const hir::Pattern* k : p.kids) {
            bindings_of(*k, out);
        }
    }

    // What a loop may change besides what it assigns (BUG-0036): every place it takes `&mut` of,
    // and every local a call argument with a `&mut` in it may point into.
    // NOLINTNEXTLINE(misc-no-recursion)
    void lent(const hir::Expr* e, std::set<hir::LocalId>& out) {
        if (e == nullptr) {
            return;
        }
        if (e->kind == hir::ExprKind::Unary && e->unop == ast::UnOp::RefMut) {
            roots(e, out);
        }
        if (e->kind == hir::ExprKind::Call) {
            for (std::size_t i = 1; i < e->kids.size(); ++i) {
                if (has_mut(e->kids[i]->type)) {
                    roots(e->kids[i], out);
                }
            }
        }
        for (const hir::Stmt* s : e->stmts) {
            lent(s, out);
        }
        for (const hir::Arm& arm : e->arms) {
            lent(arm.body, out);
            lent(arm.guard, out);
        }
        for (const hir::Expr* k : e->kids) {
            lent(k, out);
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    void lent(const hir::Stmt* s, std::set<hir::LocalId>& out) {
        if (s != nullptr) {
            lent(s->value, out);
            lent(s->body, out);
            lent(s->step, out);
        }
    }

    // A loop's changed set closed over references: what a changed reference local borrows.
    void reaches(std::set<hir::LocalId>& changed, const State& st) {
        bool grew = true;
        while (grew) {
            grew = false;
            for (const hir::LocalId l : std::set<hir::LocalId>(changed)) {
                std::set<hir::LocalId> more = points_[l];
                if (const auto t = st.targets.find(l); t != st.targets.end()) {
                    if (const hir::Expr* r = root(*t->second.place); r != nullptr) {
                        more.insert(r->local);
                    }
                }
                for (const hir::LocalId m : more) {
                    grew = changed.insert(m).second || grew;
                }
            }
        }
    }

    // The locals a loop assigns as a whole (`r = &mut m`): their targets do not hold at its head.
    // NOLINTNEXTLINE(misc-no-recursion)
    static void reassigned(const hir::Expr* e, std::set<hir::LocalId>& out) {
        if (e == nullptr) {
            return;
        }
        for (const hir::Stmt* s : e->stmts) {
            reassigned(s, out);
        }
        for (const hir::Arm& arm : e->arms) {
            reassigned(arm.body, out);
        }
        for (const hir::Expr* k : e->kids) {
            reassigned(k, out);
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    static void reassigned(const hir::Stmt* s, std::set<hir::LocalId>& out) {
        if (s == nullptr) {
            return;
        }
        if (s->kind == hir::StmtKind::Assign && s->place != nullptr &&
            s->place->kind == hir::ExprKind::Local) {
            out.insert(s->place->local);
        }
        if (s->kind == hir::StmtKind::Let) {
            out.insert(s->local);
        }
        reassigned(s->value, out);
        reassigned(s->body, out);
        reassigned(s->step, out);
    }

    // ---- Loops (docs/architecture/07-verification.md section 3, keel-control(7))

    // The locals a loop may change: every local assigned in its body or step, directly or as the
    // root of an indexed or dereferenced place. Syntactic, so nested loops and branches count.
    // NOLINTNEXTLINE(misc-no-recursion)
    static void assigned(const hir::Expr* e, std::set<hir::LocalId>& out) {
        if (e == nullptr) {
            return;
        }
        for (const hir::Stmt* s : e->stmts) {
            assigned(s, out);
        }
        for (const hir::Expr* k : e->kids) {
            assigned(k, out);
        }
    }
    // NOLINTNEXTLINE(misc-no-recursion)
    static void assigned(const hir::Stmt* s, std::set<hir::LocalId>& out) {
        if (s == nullptr) {
            return;
        }
        if (s->kind == hir::StmtKind::Assign && s->place != nullptr) {
            const hir::Expr* root = s->place;
            while (root->kind != hir::ExprKind::Local && !root->kids.empty()) {
                root = root->kids[0]; // a[i] = v and *p = v change a and p's target
            }
            if (root->kind == hir::ExprKind::Local) {
                out.insert(root->local);
            }
        }
        assigned(s->value, out);
        assigned(s->body, out);
        assigned(s->step, out);
    }

    // `while c invariant I decreases D { body }` (with a `for`'s step):
    //   1. prove I on entry (V0005);
    //   2. forget every local the loop assigns: a fresh version with only its type's range;
    //   3. assume I, then evaluate c once: its obligations are proven at the head of any iteration;
    //   4. with c assumed, run the body; at its end and at each `continue`, run the step, then
    //   prove
    //      I again (V0006) and D below its value at the head, which was >= 0 (V0007);
    //   5. carry on from every exit: the head with c false, and each `break`.
    // NOLINTNEXTLINE(misc-no-recursion)
    void loop(const hir::Stmt& s, State& st) {
        for (const hir::Expr* inv : s.invariants) {
            State here = st;
            const Term g = expr(*inv, here);
            check(here, Kind::InvariantEntry, inv->span, g, "", s.span, "this loop");
            st.path = here.path;
        }
        if (s.decreases == nullptr) {
            no_measure(st, s.span, "this `while` has no `decreases`");
        }
        std::set<hir::LocalId> changed;
        assigned(s.body, changed);
        assigned(s.step, changed);
        lent(s.body, changed); // `&mut` taken or passed in it (BUG-0036)
        lent(s.step, changed);
        reaches(changed, st); // and what the references it writes through borrow
        State head = st;
        std::set<hir::LocalId> rebound;
        reassigned(s.body, rebound);
        for (const hir::LocalId r : rebound) {
            head.targets.erase(r); // `r = &mut m` in the loop: r may borrow either
        }
        for (const hir::LocalId id : changed) {
            if (head.env.contains(id)) {
                head.env[id] = fresh(local_name(id), (*m_)[id].type);
            }
        }
        for (const hir::Expr* inv : s.invariants) {
            if (const Term g = expr(*inv, head); g != nullptr) {
                head.path.push_back(g);
            }
        }
        Loop here;
        here.s = &s;
        if (s.decreases != nullptr) {
            State at_head = head;
            here.measure = expr(*s.decreases, at_head);
        }
        const Term c = expr(*s.value, head);
        State body = head;
        State out = head;
        if (c != nullptr) {
            body.path.push_back(c);
            out.path.push_back(l_->negate(c));
        }
        loops_.push_back(here);
        (void)expr(*s.body, body);
        if (!body.done) {
            end_of_iteration(body);
        }
        std::vector<State> exits = std::move(loops_.back().exits);
        loops_.pop_back();
        exits.push_back(std::move(out));
        st = join(head, exits);
    }

    // The end of one iteration of the innermost loop, normal or by `continue`.
    // NOLINTNEXTLINE(misc-no-recursion)
    void end_of_iteration(State& st) {
        const Loop& lp = loops_.back();
        const hir::Stmt& s = *lp.s;
        if (s.step != nullptr) {
            stmt(*s.step, st); // may `break`: `for i in a..=b` stops at b
        }
        if (st.done) {
            return;
        }
        for (const hir::Expr* inv : s.invariants) {
            State here = st;
            const Term g = expr(*inv, here);
            check(here, Kind::InvariantKept, inv->span, g, "", s.span, "this loop");
        }
        if (s.decreases != nullptr && !diverges()) {
            State here = st;
            const Term now = expr(*s.decreases, here);
            Term goal = nullptr;
            if (lp.measure != nullptr && now != nullptr) {
                goal = bv_ ? bv_below(*s.decreases, now, lp.measure)
                           : l_->all({l_->le(l_->lit(0), lp.measure), l_->lt(now, lp.measure)});
            }
            check(here, Kind::Termination, s.decreases->span, goal, "", s.span, "this loop");
        }
        st.done = true;
    }

    // The state after a loop, from its exits, which all extend the head's path. One exit is the
    // state itself. Several: each local in scope gets a new version, and the path says that one of
    // the exits happened, with its own facts and its own values (no exit's condition is assumed
    // exclusive of the others: an unrepresentable condition adds none).
    State join(const State& head, std::vector<State>& exits) {
        if (exits.size() == 1) {
            State only = std::move(exits.front());
            std::erase_if(only.env, [&](const auto& kv) { return !head.env.contains(kv.first); });
            return only;
        }
        State st = head;
        st.targets = common_targets(exits);
        std::vector<Term> cases(exits.size(), nullptr);
        std::vector<std::vector<Term>> parts(exits.size());
        for (std::size_t k = 0; k < exits.size(); ++k) {
            parts[k].assign(exits[k].path.begin() + static_cast<std::ptrdiff_t>(head.path.size()),
                            exits[k].path.end());
        }
        for (auto& [id, value] : st.env) {
            bool same = true;
            for (const State& x : exits) {
                same = same && x.env.at(id) == exits.front().env.at(id);
            }
            if (same) {
                value = exits.front().env.at(id);
                continue;
            }
            value = fresh(local_name(id), (*m_)[id].type);
            for (std::size_t k = 0; k < exits.size(); ++k) {
                const Term t = exits[k].env.at(id);
                if (value != nullptr && t != nullptr && t->sort == value->sort) {
                    parts[k].push_back(l_->eq(value, t));
                }
            }
        }
        for (std::size_t k = 0; k < exits.size(); ++k) {
            cases[k] = l_->all(parts[k]);
        }
        st.path.push_back(l_->any(cases));
        return st;
    }

    // V0002: each ensures clause, with `result` the returned value, at this return.
    // NOLINTNEXTLINE(misc-no-recursion): ensures are expressions
    void postconditions(const State& st, Term value, Span at) {
        State back = st; // V0012 at each return: the result, and what `&mut` parameters point at
        if (fn_->mode == hir::Mode::Exec) {
            require_value(back, fn_->ret, fn_->ret_refinement, value, at, "when it is returned");
            for (const hir::LocalId p : fn_->params) {
                if (mut_param(p)) {
                    require_value(back, (*m_)[p].type, DefId(), back.env[p], at,
                                  "when `" + fn_name_ + "` returns");
                }
            }
        }
        for (const hir::Expr* q : fn_->ensures) {
            State here = st;
            result_ = value;
            const Term g = expr(*q, here);
            result_ = nullptr;
            if (!fn_->trait_law.empty()) { // at the impl; the rule is the trait's (KEEL-028)
                const std::string law = fn_->trait_law;
                const std::size_t dot = law.find('.');
                check(here, Kind::TraitLaw, fn_->span, g,
                      "law `" + law.substr(dot + 1) + "` of `" + law.substr(0, dot) +
                          "` may not hold for `" +
                          fn_->instance.substr(1, fn_->instance.size() - 2) + "`",
                      q->span, "the law");
            } else if (fn_->is_law) {
                check(here, Kind::Law, q->span, g, "");
            } else {
                check(here, Kind::Postcondition, q->span, g, "", at);
            }
        }
    }

    const hir::Module* m_;
    const Interner* names_;
    logic::Logic* l_;
    const std::map<DefId, const hir::Function*>* fns_;
    const std::map<DefId, const hir::Const*>* consts_;
    std::vector<Obligation>* out_;

    const hir::Function* fn_ = nullptr;
    std::string fn_name_;
    const hir::Function* utf8_ = nullptr;        // std.str's utf8, when std.str is in the program
    const hir::Function* is_boundary_ = nullptr; // and its is_boundary
    std::vector<Term> facts_;                    // definitions and ranges: true on every path
    std::set<Term> bridged_;                     // same_handle() facts already stated
    struct Bundle {
        std::vector<Term> facts;
        std::set<std::string> apps;
    };
    std::vector<Bundle> laws_; // laws as facts, each assumed where relevant() finds it reached
    std::map<hir::LocalId, Term> entry_; // values at entry, for old()
    Term result_ = nullptr;              // `result`, while translating an ensures
    bool bv_ = false; // a @bitvector function's proof: its integers are bit-vectors (KEEL-088)
    std::map<hir::LocalId, Ival> int_ivals_; // an int local's or parameter's values (KEEL-088)
    std::size_t ival_depth_ = 0;             // spec calls whose bodies ival() is inside
    std::map<std::string, unsigned> versions_;
    std::map<DefId, unsigned> depth_;    // how deep each spec fn's unfolding is (KEEL-041)
    std::map<DefId, unsigned> fuel_;     // `reveal f with fuel n` in the current function
    std::set<std::string> constructors_; // whose facts are known (KEEL-041)
    std::set<Term> built_; // sequences built in specs whose facts are known (KEEL-096)
    int quiet_ = 0;        // > 0 inside a transparent exec body: its proof is its own
    std::vector<logic::Binder> enclosing_; // the enclosing quantifiers' variables (expand())
    int as_values_ = 0; // > 0 stating a law as a fact: pure calls are values, not bodies
    int trusted_ = 0;   // > 0 inside a trusted block (keel-trusted(7))
    std::vector<const hir::Stmt*> assumes_; // the trusted block's `assume`s, in order
    unsigned unfolding_ = 0;                // > 0 inside any unfolding
    std::set<std::pair<std::uint32_t, std::uint32_t>> reported_; // V0011 spans
    std::string why_; // why the last value was not representable

    int pure_ = 0;                    // > 0 inside a quantifier's body
    std::vector<hir::LocalId> bound_; // the variables of the quantifiers being translated
    unsigned binders_ = 0;            // numbers the bound variables of quantified facts
    std::map<const hir::Expr*, std::pair<Term, Term>> places_; // an assignment's indexings
    std::map<hir::LocalId, std::set<hir::LocalId>> points_;    // what each local's references reach
    std::vector<hir::LocalId> lent_on_; // reference locals passed as `&mut` to the current call

    struct Loop {
        const hir::Stmt* s = nullptr;
        Term measure = nullptr;   // its decreases at the head of the iteration
        std::vector<State> exits; // the states at its `break`s
    };
    std::vector<Loop> loops_;                  // the loops being proved, innermost last
    std::vector<Term> entry_measure_;          // the function's decreases at entry
    const std::set<DefId>* cycle_ = nullptr;   // the functions in this one's cycle of calls
    const std::set<DefId>* writers_ = nullptr; // those that may run trusted code (writers())
    std::set<hir::LocalId> exposed_;           // what a pointer may reach (exposed())

  public:
    void set_cycle(const std::set<DefId>& cycle) { cycle_ = &cycle; }
    void set_writers(const std::set<DefId>& writers) { writers_ = &writers; }
};

} // namespace

namespace {

// The functions `e` calls directly.
// NOLINTNEXTLINE(misc-no-recursion)
void callees(const hir::Expr* e, std::set<DefId>& out);
// NOLINTNEXTLINE(misc-no-recursion)
void callees(const hir::Stmt* s, std::set<DefId>& out) {
    if (s == nullptr) {
        return;
    }
    callees(s->place, out);
    callees(s->value, out);
    callees(s->body, out);
    callees(s->decreases, out);
    callees(s->step, out);
    for (const hir::Expr* inv : s->invariants) {
        callees(inv, out);
    }
}
// NOLINTNEXTLINE(misc-no-recursion)
void callees(const hir::Expr* e, std::set<DefId>& out) {
    if (e == nullptr) {
        return;
    }
    if (e->kind == hir::ExprKind::Call && e->kids[0]->kind == hir::ExprKind::Item) {
        out.insert(e->kids[0]->def);
    }
    for (const hir::Expr* k : e->kids) {
        callees(k, out);
    }
    for (const hir::Stmt* s : e->stmts) {
        callees(s, out);
    }
}

// For each function, the functions in its cycle of calls: g such that f reaches g and g reaches
// f. f is in its own set only when it is recursive.
std::map<DefId, std::set<DefId>> cycles(const hir::Module& module) {
    std::map<DefId, std::set<DefId>> calls;
    for (const hir::Function& f : module.functions) {
        std::set<DefId>& c = calls[f.def];
        callees(f.body, c);
        for (const auto* clauses : {&f.requires_, &f.ensures, &f.decreases}) {
            for (const hir::Expr* x : *clauses) {
                callees(x, c);
            }
        }
    }
    std::map<DefId, std::set<DefId>> reach;
    for (const auto& [f, direct] : calls) {
        std::set<DefId>& r = reach[f];
        std::vector<DefId> todo(direct.begin(), direct.end());
        while (!todo.empty()) {
            const DefId g = todo.back();
            todo.pop_back();
            if (!r.insert(g).second) {
                continue;
            }
            if (const auto it = calls.find(g); it != calls.end()) {
                todo.insert(todo.end(), it->second.begin(), it->second.end());
            }
        }
    }
    std::map<DefId, std::set<DefId>> out;
    for (const auto& [f, r] : reach) {
        for (const DefId g : r) {
            if (const auto back = reach.find(g); back != reach.end() && back->second.contains(f)) {
                out[f].insert(g);
            }
        }
    }
    return out;
}

// NOLINTNEXTLINE(misc-no-recursion)
bool has_trusted(const hir::Expr* e);
// NOLINTNEXTLINE(misc-no-recursion)
bool has_trusted(const hir::Stmt* s) {
    return s != nullptr && (has_trusted(s->place) || has_trusted(s->value) || has_trusted(s->body));
}
// NOLINTNEXTLINE(misc-no-recursion)
bool has_trusted(const hir::Expr* e) {
    if (e == nullptr) {
        return false;
    }
    if (e->trusted) {
        return true;
    }
    bool (*const in_expr)(const hir::Expr*) = has_trusted;
    bool (*const in_stmt)(const hir::Stmt*) = has_trusted;
    return std::ranges::any_of(e->kids, in_expr) || std::ranges::any_of(e->stmts, in_stmt);
}

// The functions that may run trusted code with a body, and so write through a raw pointer
// what their caller exposed (keel-trusted(7)): a trusted fn with a body, an extern, a function
// with a trusted block, and every function that calls one of them. std's own bodyless trusted fns
// are the compiler's and write only what their contracts say.
std::set<DefId> writers(const hir::Module& module) {
    std::map<DefId, std::set<DefId>> calls;
    std::set<DefId> out;
    for (const hir::Function& f : module.functions) {
        callees(f.body, calls[f.def]);
        if (f.unverified || f.is_extern || has_trusted(f.body)) { // an extern is C (KEEL-081)
            out.insert(f.def);
        }
    }
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& [f, direct] : calls) {
            if (!out.contains(f) && std::any_of(direct.begin(), direct.end(),
                                                [&](DefId g) { return out.contains(g); })) {
                out.insert(f);
                grew = true;
            }
        }
    }
    return out;
}

} // namespace

std::unique_ptr<Obligations> generate(const hir::Module& module, const Interner& names,
                                      const std::function<bool(const hir::Function&)>& include) {
    auto out = std::make_unique<Obligations>();
    std::map<DefId, const hir::Function*> fns;
    for (const hir::Function& f : module.functions) {
        fns[f.def] = &f;
    }
    std::map<DefId, const hir::Const*> consts;
    for (const hir::Const& c : module.consts) {
        consts[c.def] = &c;
    }
    std::map<DefId, std::set<DefId>> cycle = cycles(module);
    const std::set<DefId> writing = writers(module);
    // Spec fns too: a definition makes no claim, but a recursive one must terminate, and the
    // functions it calls must have their requires met.
    for (const hir::Deferred& d : module.deferred) { // P1: reported, never skipped (BUG-0029)
        Obligation o;
        o.kind = Kind::Unsupported;
        o.span = d.span;
        o.detail = d.what;
        out->items.push_back(std::move(o));
    }
    for (const hir::Function& f : module.functions) {
        if (f.unverified) {
            continue; // a trusted fn's body is believed: callers use its contract (keel-trusted(7))
        }
        if (include && !include(f)) {
            continue;
        }
        FunctionVc vc(module, names, out->logic, fns, consts, out->items);
        vc.set_cycle(cycle[f.def]);
        vc.set_writers(writing);
        vc.run(f);
    }
    return out;
}

} // namespace keel::vc
