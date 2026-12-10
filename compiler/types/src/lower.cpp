// Lowering the typed AST to HIR (KEEL-023): docs/architecture/05-type-checker.md section 6. Names
// become locals or items, `T.MAX` becomes its value, `x += e` becomes `x = x + e`, a comparison
// chain becomes && with each shared operand bound once, and parentheses disappear. Constructs a
// later ticket lowers (quantifiers, arrays, match, for, ...) become Opaque nodes that keep their
// AST.
#include "keel/types.h"

#include "builtins.h"
#include "literal.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace keel::types {

namespace {

using ast::as;
using ast::ExprKind;

// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
class Lowerer {
  public:
    Lowerer(const resolve::Resolution& r, const Interner& names, Typing& typing, hir::Module& out,
            DiagSink* diags)
        : r_(&r), names_(&names), typing_(&typing), out_(&out), diags_(diags) {}

    void module(const ast::Module& m) {
        owners(m);
        const std::span<const resolve::Def> defs = r_->defs.all();
        for (std::size_t i = 0; i < defs.size(); ++i) { // each invariant's and `where`'s self
            if (defs[i].kind == resolve::DefKind::SelfParam && defs[i].decl == nullptr &&
                defs[i].parent.valid()) {
                self_of_[defs[i].parent] = resolve::DefId(static_cast<resolve::DefId::Raw>(i));
            }
        }
        for (auto [def, adt] : typing_->adts) { // the HIR's types carry no refinements
            for (hir::AdtField& f : adt.fields) {
                f.refinement = top_refinement(f.type); // (a nested one: deferred, item())
                nested_in_fields_ = nested_in_fields_ || nested(f.type);
                f.type = typing_->types.strip_refinements(f.type);
            }
            for (hir::AdtVariant& v : adt.variants) {
                for (TypeId& p : v.payload) {
                    p = typing_->types.strip_refinements(p);
                }
            }
            adt.module = def.valid() && def.raw() < r_->defs.size() ? r_->defs[def].module : 0;
            out_->adts.emplace(def, std::move(adt));
        }
        drop_impls();
        for (const ast::Item* it : m.items) {
            if (!ast::has_errors(*it, *names_)) {
                predicates(*it);
            }
        }
        for (const ast::Item* it : m.items) {
            if (!ast::has_errors(*it, *names_)) {
                item(*it);
            }
        }
        drain();
        instance_invariants(m);
        drain(); // the generic spec fns they call
        note_unused_generics();
        models();
    }

    // A generic struct's invariant, lowered again for each instance the program has: with its
    // type arguments in place, as a generic function's body is (KEEL-125, BUG-0054).
    void instance_invariants(const ast::Module& m) {
        for (const ast::Item* it : m.items) {
            if (it->kind != ast::ItemKind::Struct || ast::has_errors(*it, *names_) ||
                as<ast::StructItem>(*it).type_params.empty() ||
                as<ast::StructItem>(*it).invariant == nullptr) {
                continue;
            }
            const resolve::DefId def = r_->decl_of(it);
            const auto a = out_->adts.find(def);
            if (a == out_->adts.end()) {
                continue;
            }
            const std::size_t known = typing_->types.size(); // those lowering made
            for (std::size_t i = 0; i < known; ++i) {
                const TypeId t(static_cast<TypeId::Raw>(i));
                const hir::Type x = typing_->types[t]; // a copy: lowering interns
                if (x.kind != TypeKind::Adt || x.def != def || has_param(t)) {
                    continue;
                }
                const std::vector<TypeId> saved = std::move(subst_);
                subst_ = x.params;
                if (const auto p = predicate(*it)) {
                    out_->adts[def].instance_invariants.emplace_back(t, *p);
                }
                subst_ = saved;
            }
        }
    }
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    [[nodiscard]] bool has_param(TypeId t) const {
        const hir::Type& x = typing_->types[t];
        if (x.kind == TypeKind::Param) {
            return true;
        }
        return std::any_of(x.params.begin(), x.params.end(),
                           [&](TypeId p) { return has_param(p); }) ||
               (x.ret.valid() && has_param(x.ret));
    }

    // Each instance of Vec or Box the program has, as the prover sees it (std.vec(3), std.box(3)).
    void models() {
        TypeTable& types = typing_->types;
        for (std::size_t i = 0; i < types.size(); ++i) {
            const TypeId t(static_cast<TypeId::Raw>(i));
            const hir::Type x = types[t]; // a copy: interning below may grow the table
            const auto a = out_->adts.find(x.def);
            if (x.kind != TypeKind::Adt || a == out_->adts.end() || x.params.empty()) {
                continue;
            }
            if (a->second.builtin == hir::Builtin::Vec) {
                out_->models[t] = types.seq(x.params[0]);
            } else if (a->second.builtin == hir::Builtin::Box) {
                out_->models[t] = x.params[0];
            }
        }
    }

  private:
    // What runs when a value of each struct or enum with an `impl Drop` is dropped (KEEL-073).
    void drop_impls() {
        for (const types::TraitImpl& ti : typing_->impls) {
            const hir::Type& t = typing_->types[ti.type];
            if (ti.trait == typing_->drop_trait && t.kind == TypeKind::Adt &&
                out_->adts.contains(t.def) && !ti.methods.empty()) {
                out_->adts[t.def].drop = ti.methods.front().second;
            }
        }
    }

    void owners(const ast::Module& m) {
        for (const ast::Item* it : m.items) { // each method's impl, for its C name (BUG-0040)
            if (it->kind == ast::ItemKind::Impl) {
                for (const ast::Item* member : as<ast::ImplItem>(*it).items) {
                    impl_of_fn_[member] = &as<ast::ImplItem>(*it);
                }
            }
        }
    }

    void drain() { // the instances and impls used, and theirs
        while (!pending_.empty() || !impl_queue_.empty()) {
            if (!impl_queue_.empty()) {
                const types::TraitImpl* ti = impl_queue_.back();
                impl_queue_.pop_back();
                impl_body(*ti);
                continue;
            }
            const Pending p = pending_.back();
            pending_.pop_back();
            const std::vector<TypeId> saved = std::move(subst_);
            subst_ = p.args;
            depth_ = p.depth;
            origin_ = p.origin;
            fn(*p.f, p.id, p.label, p.args);
            subst_ = saved;
            depth_ = 0;
        }
    }

    // ---- Generic instances (keel-generics(7), KEEL-090): each generic fn is lowered once per
    // list of type arguments a call uses, with the arguments in place of its parameters, as a
    // function of its own; the generic itself is never lowered.

    struct Pending {
        const ast::FnItem* f;
        resolve::DefId id;
        std::vector<TypeId> args;
        std::string label;
        std::size_t depth = 0; // instances between it and code that is not generic
        Span origin;           // the call in code that is not generic that led to it
    };

    // The instance of generic `generic` for `args` (in the current instance's terms), called at
    // `at`. Past kMaxInstanceDepth instances deep it is T0001 and the generic itself, which is
    // never lowered: the program stops at the type checker's diagnostics.
    resolve::DefId instance(resolve::DefId generic, std::vector<TypeId> args, Span at) {
        for (TypeId& a : args) {
            a = subst(a);
        }
        const auto key = std::make_pair(generic, args);
        if (const auto it = instances_.find(key); it != instances_.end()) {
            return it->second;
        }
        std::unordered_map<TypeId, std::size_t> sizes;
        std::size_t size = 0;
        for (const TypeId a : args) {
            size += type_size(a, sizes);
        }
        if (depth_ + 1 > kMaxInstanceDepth || size > kMaxInstanceSize) {
            if (diags_ != nullptr && !too_deep_) {
                too_deep_ = true;
                Diagnostic d(Code::T0001, at,
                             "`" + std::string(names_->str(r_->defs[generic].name)) +
                                 "` is instantiated without end: each instance calls one at a "
                                 "larger type");
                d.with_help("make the recursion keep its type arguments as they are "
                            "(keel-generics(7))");
                diags_->report(std::move(d));
            }
            return generic;
        }
        const resolve::DefId id(
            static_cast<resolve::DefId::Raw>(r_->defs.size() + instances_.size()));
        instances_.emplace(key, id);
        std::string label = "<";
        for (std::size_t i = 0; i < args.size(); ++i) {
            label += (i == 0 ? "" : ", ") + typing_->types.name(args[i]);
        }
        const auto* f = static_cast<const ast::FnItem*>(r_->defs[generic].decl);
        pending_.push_back({f, id, args, label + ">", depth_ + 1, depth_ == 0 ? at : origin_});
        if (const auto b = typing_->bounds.find(generic); b != typing_->bounds.end()) {
            for (std::size_t i = 0; i < b->second.size() && i < args.size(); ++i) {
                for (const resolve::DefId trait : b->second[i]) { // the std impls it relies on
                    const types::TraitImpl* ti = typing_->impl_of(trait, args[i]);
                    if (ti != nullptr && ti->in_std) {
                        use_impl(*ti); // proven for this program (keel-generics(7) CORE TRAITS)
                    }
                }
            }
        }
        generic_of_[id] = generic;
        return id;
    }
    // How many parts a type has, counted as written (so `Pair<Pair<u8, u8>, Pair<u8, u8>>` is 7),
    // without writing it out: past kMaxInstanceSize it stops counting.
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    std::size_t type_size(TypeId t, std::unordered_map<TypeId, std::size_t>& memo) const {
        if (const auto it = memo.find(t); it != memo.end()) {
            return it->second;
        }
        std::size_t n = 1;
        const hir::Type& x = typing_->types[t];
        for (const TypeId p : x.params) {
            n = std::min(n + type_size(p, memo), kMaxInstanceSize + 1);
        }
        if (x.ret.valid()) {
            n = std::min(n + type_size(x.ret, memo), kMaxInstanceSize + 1);
        }
        return memo[t] = n;
    }
    static constexpr std::size_t kMaxInstanceSize = 256;

    // t with the current instance's type arguments in place of its parameters.
    TypeId subst(TypeId t) { return subst_.empty() ? t : typing_->types.substitute(t, subst_); }
    [[nodiscard]] bool generic(const ast::FnItem& f) const {
        return !f.type_params.empty() || generic_impl_;
    }
    // ---- Predicates (KEEL-040): a struct's invariant and an alias's `where`, each a spec bool
    // over a `self` local; in an invariant the fields are also named bare (keel-types(7)).

    void predicates(const ast::Item& it) {
        const resolve::DefId def = r_->decl_of(&it);
        const auto p = predicate(it);
        if (!p) {
            return;
        }
        if (it.kind == ast::ItemKind::Struct) {
            if (const auto a = out_->adts.find(def); a != out_->adts.end()) {
                a->second.invariant = *p;
            }
        } else {
            out_->refinements[def] = *p;
        }
    }
    // An invariant's or `where`'s predicate, in the current instance's terms.
    std::optional<hir::Predicate> predicate(const ast::Item& it) {
        const resolve::DefId def = r_->decl_of(&it);
        const auto self = self_of_.find(def);
        if (!def.valid() || self == self_of_.end()) {
            return std::nullopt;
        }
        const ast::Expr* body = nullptr;
        if (it.kind == ast::ItemKind::Struct) {
            body = as<ast::StructItem>(it).invariant;
        } else if (it.kind == ast::ItemKind::Alias) {
            body = as<ast::AliasItem>(it).where;
        }
        if (body == nullptr) {
            return std::nullopt;
        }
        hir::Predicate p;
        p.self = local(nullptr, r_->defs[self->second].name, it.span, hir::Mode::Spec, false);
        out_->locals[p.self.raw()].type =
            typing_->types.strip_refinements(raw_def_type(self->second));
        locals_[self->second] = p.self;
        predicate_self_ = p.self;
        p.body = expr(*body);
        predicate_self_ = hir::LocalId();
        return p;
    }

    // The alias of a refinement type written at the top of `t` (`Port`, or `&Port`, read
    // through), when its base has none of its own; invalid otherwise.
    [[nodiscard]] resolve::DefId top_refinement(TypeId t) const {
        const TypeTable& types = typing_->types;
        if (types[t].kind == TypeKind::Ref) {
            t = types[t].params[0];
        }
        if (types[t].kind == TypeKind::Refined && !types.has_refinement(types[t].params[0])) {
            return types[t].def;
        }
        return {};
    }
    // A refinement the prover cannot place yet: inside another type (`[Port; 4]`), or of a
    // refinement (W4: V0011, keel-types(7)).
    [[nodiscard]] bool nested(TypeId t) const {
        return typing_->types.has_refinement(t) && !top_refinement(t).valid();
    }

    // ---- Items

    void item(const ast::Item& it) {
        if (it.kind == ast::ItemKind::Fn) {
            if (!generic(as<ast::FnItem>(it))) {
                fn(as<ast::FnItem>(it));
            } else if (const resolve::DefId d = r_->decl_of(&it);
                       d.valid() && !r_->modules[r_->defs[d].module].starts_with("std.")) {
                generics_seen_.push_back(d); // proved only through its instances
            }
        } else if (it.kind == ast::ItemKind::Const) {
            const auto& c = as<ast::ConstItem>(it);
            hir::Const hc;
            hc.def = r_->decl_of(&it);
            hc.name = c.name.name;
            hc.type = def_type(hc.def);
            hc.value = expr(*c.value);
            hc.is_assert = c.is_assert;
            if (c.is_assert) {
                hc.type = hc.value->type; // its condition's: the item itself holds nothing
            }
            if (const auto p = typing_->placements.find(&it); p != typing_->placements.end()) {
                hc.section = p->second.section; // keel-layout(7): stored in memory
                hc.align = p->second.align;
            }
            out_->consts.push_back(hc);
        } else if (it.kind == ast::ItemKind::Impl && !as<ast::ImplItem>(it).trait_path.empty()) {
            for (const types::TraitImpl& ti : typing_->impls) { // KEEL-028: with its trait's laws
                if (ti.item == &it && !ti.in_std) {
                    use_impl(ti); // std's: when a program uses them
                }
            }
        } else if (it.kind == ast::ItemKind::Impl) {
            generic_impl_ = !as<ast::ImplItem>(it).type_params.empty(); // lowered per instance
            for (const ast::Item* member : as<ast::ImplItem>(it).items) {
                item(*member);
            }
            generic_impl_ = false;
        } else if (it.kind == ast::ItemKind::Law) {
            law(as<ast::LawItem>(it));
        } else if (it.kind == ast::ItemKind::Test) {
            test(as<ast::TestItem>(it));
        }
        // structs, enums and aliases make no claim of their own: their predicates are lowered by
        // predicates() and proved where values flow (KEEL-040)
        if (it.kind == ast::ItemKind::Struct && nested_fields(as<ast::StructItem>(it))) {
            out_->deferred.push_back(
                {it.span, "a refinement inside a field's type is proved from W4"});
        }
    }

    [[nodiscard]] bool nested_fields(const ast::StructItem& st) const {
        const auto a = typing_->adts.find(r_->decl_of(&st));
        if (a == typing_->adts.end()) {
            return false;
        }
        return std::any_of(a->second.fields.begin(), a->second.fields.end(),
                           [&](const hir::AdtField& f) { return nested(f.type); });
    }

    void fn(const ast::FnItem& f, resolve::DefId as_instance = {}, std::string label = {},
            std::vector<TypeId> args = {}) {
        refined_ = false;
        hir::Function hf;
        hf.def = as_instance.valid() ? as_instance : r_->decl_of(&f);
        hf.instance = std::move(label);
        hf.instance_args = std::move(args);
        if (as_instance.valid()) {
            hf.generic = r_->decl_of(&f); // `reveal f` names the generic (KEEL-092)
        }
        hf.name = f.name.name;
        if (const auto im = impl_of_fn_.find(&f); im != impl_of_fn_.end()) {
            hf.owner = type_text(*im->second->type);
        }
        hf.span = f.span;
        hf.mode = hir::Mode::Exec;
        if (f.is_spec) {
            hf.mode = hir::Mode::Spec;
        } else if (f.is_lemma) {
            hf.mode = hir::Mode::Ghost; // a lemma's body is ghost
        }
        const TypeId sig = raw_def_type(hf.def);
        hf.ret = typing_->types[sig].kind == TypeKind::Fn
                     ? typing_->types.strip_refinements(typing_->types[sig].ret)
                     : typing_->types.opaque();
        ret_ = hf.ret; // `?` returns it (KEEL-027)
        if (typing_->types[sig].kind == TypeKind::Fn) {
            const TypeId raw_ret = typing_->types[sig].ret;
            hf.ret_refinement = top_refinement(raw_ret);
            refined_ = refined_ || nested(raw_ret);
            for (const TypeId p : typing_->types[sig].params) {
                refined_ = refined_ || nested(p);
            }
        }
        for (const ast::Param& p : f.params) {
            const resolve::DefId pd = r_->decl_of(&p);
            const Symbol pname = p.self_kind != ast::SelfKind::None && pd.valid()
                                     ? r_->defs[pd].name // `self`
                                     : p.name.name;
            hf.params.push_back(local(&p, pname, p.span, hf.mode, false));
        }
        contracts(f, hf);
        reveals_.clear();
        hf.trusted = f.is_trusted && f.body == nullptr; // std's, written by the backend (KEEL-074)
        hf.body = f.body != nullptr ? expr(*f.body) : nullptr;
        hf.reveals = reveals_;
        // keel-functions(7): a pure fn (no `&mut` parameter) with an `=` body is transparent to
        // the specs of its module
        hf.unverified = f.is_trusted && f.body != nullptr; // keel-trusted(7)
        linkage(f, hf);
        hf.transparent = hf.mode == hir::Mode::Exec && f.expr_body && !f.is_trusted &&
                         std::none_of(hf.params.begin(), hf.params.end(), [&](hir::LocalId p) {
                             const hir::Type& t = typing_->types[(*out_)[p].type];
                             return t.kind == TypeKind::Ref && t.is_mut;
                         });
        if (refined_) {
            // A refinement the prover cannot place (inside another type): reported, never skipped.
            out_->deferred.push_back(
                {f.span, "a refinement inside another type is proved from W4"});
        }
        const resolve::DefId source = generic_of_.contains(hf.def) ? generic_of_[hf.def] : hf.def;
        hf.module = source.valid() ? r_->defs[source].module : 0;
        hf.is_pub = source.valid() && r_->defs[source].is_pub;
        out_->functions.push_back(std::move(hf));
    }

    // A fn's contracts. An impl's method of a trait has the trait's, its parameters the impl's,
    // `Self` the impl's type, and its own `decreases` for its recursion (KEEL-028).
    void contracts(const ast::FnItem& f, hir::Function& hf) {
        const ast::FnItem& with = trait_fn_ != nullptr ? *trait_fn_ : f;
        std::vector<TypeId> saved;
        if (trait_fn_ != nullptr) {
            for (std::size_t i = 0; i < trait_fn_->params.size() && i < hf.params.size(); ++i) {
                locals_[r_->decl_of(&trait_fn_->params[i])] = hf.params[i];
            }
            saved = std::move(subst_);
            subst_ = {trait_self_};
        }
        for (const ast::Contract& c : with.contracts) {
            const hir::Expr* lowered = expr(*c.expr);
            if (c.kind == ast::ContractKind::Requires) {
                hf.requires_.push_back(lowered);
            } else if (c.kind == ast::ContractKind::Ensures) {
                hf.ensures.push_back(lowered);
            } else {
                hf.decreases.push_back(lowered);
            }
        }
        if (trait_fn_ != nullptr) {
            subst_ = std::move(saved);
            for (const ast::Contract& c : f.contracts) {
                if (c.kind == ast::ContractKind::Decreases) { // the impl's own: its recursion
                    hf.decreases.push_back(expr(*c.expr));
                }
            }
        }
    }

    // A test block (keel-test(1)): an exec function with no name or parameters, returning ().
    void test(const ast::TestItem& t) {
        hir::Function hf;
        hf.def = r_->decl_of(&t);
        hf.test_name = t.name;
        hf.span = t.span;
        hf.mode = hir::Mode::Exec;
        hf.ret = typing_->types.unit();
        reveals_.clear();
        hf.body = block(*t.body);
        hf.reveals = reveals_;
        hf.module = hf.def.valid() ? r_->defs[hf.def].module : 0;
        out_->functions.push_back(std::move(hf));
    }

    // A law (keel-spec(7) LAWS): a ghost function whose parameters range over their types, whose
    // body is its `by` block and whose one ensures is its rule (proven as V0013).
    void law(const ast::LawItem& l) {
        refined_ = false;
        hir::Function hf;
        hf.def = r_->decl_of(&l);
        hf.name = l.name.name;
        hf.span = l.span;
        hf.mode = hir::Mode::Ghost;
        hf.is_law = true;
        hf.ret = typing_->types.unit();
        for (const ast::Param& p : l.params) {
            hf.params.push_back(local(&p, p.name.name, p.span, hir::Mode::Spec, false));
        }
        hf.ensures.push_back(expr(*l.rule));
        reveals_.clear();
        hf.body = l.proof != nullptr ? block(*l.proof) : nullptr;
        hf.reveals = reveals_;
        if (refined_) {
            out_->deferred.push_back(
                {l.span, "a refinement inside another type is proved from W4"});
        }
        const resolve::DefId source = generic_of_.contains(hf.def) ? generic_of_[hf.def] : hf.def;
        hf.module = source.valid() ? r_->defs[source].module : 0;
        hf.is_pub = source.valid() && r_->defs[source].is_pub;
        out_->functions.push_back(std::move(hf));
    }

    // ---- Locals and lookups

    [[nodiscard]] TypeId raw_def_type(resolve::DefId id) {
        if (const auto g = generic_of_.find(id); g != generic_of_.end()) {
            id = g->second; // an instance's signature is its generic's, substituted below
        }
        const auto it = typing_->defs.find(id);
        return subst(it == typing_->defs.end() ? typing_->types.opaque() : it->second);
    }
    // A definition's type in the HIR: refinements stripped; a nested one noted (W4).
    TypeId def_type(resolve::DefId id) {
        const TypeId t = raw_def_type(id);
        refined_ = refined_ || nested(t);
        return typing_->types.strip_refinements(t);
    }

    hir::LocalId local(const void* decl, Symbol name, Span span, hir::Mode mode, bool is_mut) {
        const resolve::DefId def = r_->decl_of(decl);
        hir::Local l;
        l.name = name;
        l.type = def_type(def);
        l.mode = mode;
        l.is_mut = is_mut;
        l.span = span;
        l.refinement = def.valid() ? top_refinement(raw_def_type(def)) : resolve::DefId();
        const hir::LocalId id = out_->local(l);
        if (def.valid()) {
            locals_[def] = id;
        }
        return id;
    }

    [[nodiscard]] TypeId type_of(const ast::Expr& e) {
        const auto it = typing_->exprs.find(&e);
        return subst(it == typing_->exprs.end() ? typing_->types.opaque() : it->second); // stripped
    }
    [[nodiscard]] hir::Mode mode_of(const ast::Expr& e) const {
        const auto it = typing_->modes.find(&e);
        return it == typing_->modes.end() ? hir::Mode::Exec : it->second;
    }

    hir::Expr& node(hir::ExprKind kind, const ast::Expr& from) {
        hir::Expr& e = out_->expr(kind, type_of(from), mode_of(from), from.span);
        e.origin = &from;
        return e;
    }

    // How C sees it: an extern, an export, its section, naked (KEEL-081, KEEL-083).
    void linkage(const ast::FnItem& f, hir::Function& hf) const {
        hf.is_extern = f.is_extern; // its body is C
        if (const auto ex = typing_->exports.find(&f); ex != typing_->exports.end()) {
            hf.export_name = ex->second;
        }
        if (const auto p = typing_->placements.find(&f); p != typing_->placements.end()) {
            hf.section = p->second.section; // keel-layout(7)
            hf.naked = p->second.naked;
            hf.panic_handler = p->second.panic_handler;
            hf.bitvector = p->second.bitvector;
        }
    }

    // A call: a layout query, a spec operation, a method, a pointer's `add`, an enum variant, or
    // a call of a function.
    // NOLINTNEXTLINE(misc-no-recursion)
    const hir::Expr* call_expr(const ast::Expr& e) {
        const auto& c = as<ast::CallExpr>(e);
        if (const hir::Expr* n = layout_literal(c)) {
            return n;
        }
        if (const auto op = typing_->spec_ops.find(&e); op != typing_->spec_ops.end()) {
            return spec_op(e, c, op->second);
        }
        if (const auto it = typing_->methods.find(&e); it != typing_->methods.end()) {
            return method_call(e, c, it->second);
        }
        if (typing_->ptr_adds.contains(&c)) { // `p.add(n)`: `p + n` on a raw pointer
            hir::Expr& b = node(hir::ExprKind::Binary, e);
            b.binop = ast::BinOp::Add;
            b.kids = {expr(*as<ast::FieldExpr>(*c.callee).base), expr(*c.args[0])};
            return &b;
        }
        if (const auto v = variant_of(*c.callee)) {
            return variant(e, *v, c.args);
        }
        hir::Expr& h = node(hir::ExprKind::Call, e);
        h.kids.push_back(expr(*c.callee));
        h.kids[0] = callee_instance(c, *h.kids[0]);
        const hir::Type fn = typing_->types[h.kids[0]->type]; // a copy: ref() interns
        for (std::size_t i = 0; i < c.args.size(); ++i) {
            const hir::Expr* a = expr(*c.args[i]);
            const bool by_ref = fn.kind == TypeKind::Fn && i < fn.params.size() &&
                                typing_->types[fn.params[i]].kind == TypeKind::Ref;
            if (by_ref && h.mode != hir::Mode::Exec &&
                typing_->types[a->type].kind != TypeKind::Ref) {
                // the implicit borrow in specs (types.cpp borrows())
                hir::Expr& b = out_->expr(hir::ExprKind::Unary, typing_->types.ref(a->type, false),
                                          a->mode, a->span);
                b.unop = ast::UnOp::Ref;
                b.kids = {a};
                a = &b;
            }
            h.kids.push_back(a);
        }
        return &h;
    }

    // size_of::<T>() or align_of::<T>(): an Int, its value filled once layouts are known.
    const hir::Expr* layout_literal(const ast::CallExpr& c) {
        const auto q = typing_->layout_queries.find(&c);
        if (q == typing_->layout_queries.end()) {
            return nullptr;
        }
        hir::Expr& n = node(hir::ExprKind::Int, c);
        out_->layout_literals.push_back(
            {.expr = &n,
             .type = subst(q->second.type), // in an instance, of its type argument
             .align = q->second.align,
             .instance_at = depth_ > 0 ? std::optional(origin_) : std::nullopt});
        return &n;
    }

    // ---- Expressions

    // keel-trusted(7) INLINE ASSEMBLY: the operands in written order, a value for each non-clobber.
    const hir::Expr* asm_expr(const ast::AsmExpr& a) {
        hir::Expr& h = node(hir::ExprKind::Asm, a);
        h.text = a.tmpl;
        for (const ast::AsmOperand& op : a.operands) {
            h.asm_ops.push_back(hir::AsmOperand{
                .dir = op.dir,
                .reg = op.reg.valid() ? hir::string_bytes(names_->str(op.reg)) : std::string()});
            if (op.dir != ast::AsmDir::Clobber && op.value != nullptr) {
                h.kids.push_back(expr(*op.value));
            }
        }
        return &h;
    }

    const hir::Expr* expr(const ast::Expr& e) {
        switch (e.kind) {
        case ExprKind::Int:
            return int_literal(e, as<ast::LitExpr>(e), false);
        case ExprKind::Bool: {
            hir::Expr& b = node(hir::ExprKind::Bool, e);
            b.value = as<ast::LitExpr>(e).value ? 1 : 0;
            return &b;
        }
        case ExprKind::Str: {
            hir::Expr& s = node(hir::ExprKind::Str, e);
            s.text = as<ast::LitExpr>(e).text;
            return &s;
        }
        case ExprKind::Byte: {
            hir::Expr& b = node(hir::ExprKind::Int, e); // a byte is a u8
            b.value = byte_value(names_->str(as<ast::LitExpr>(e).text));
            return &b;
        }
        case ExprKind::Name:
            return name(e);
        case ExprKind::Result:
            return &node(hir::ExprKind::Result, e);
        case ExprKind::Paren:
            return expr(*as<ast::ParenExpr>(e).inner);
        case ExprKind::Block:
            return block(as<ast::BlockExpr>(e));
        case ExprKind::If: {
            const auto& i = as<ast::IfExpr>(e);
            hir::Expr& h = node(hir::ExprKind::If, e);
            h.kids = {expr(*i.cond), expr(*i.then)};
            if (i.otherwise != nullptr) {
                h.kids.push_back(expr(*i.otherwise));
            }
            return &h;
        }
        case ExprKind::Unary:
            return unary(e, as<ast::UnaryExpr>(e));
        case ExprKind::Cast: {
            hir::Expr& c = node(hir::ExprKind::Cast, e);
            c.kids = {expr(*as<ast::CastExpr>(e).value)};
            return &c;
        }
        case ExprKind::Binary:
            return binary(e, as<ast::BinaryExpr>(e));
        case ExprKind::Chain:
            return chain(e, as<ast::ChainExpr>(e));
        case ExprKind::Call:
            return call_expr(e);
        case ExprKind::Field:
            return field(e, as<ast::FieldExpr>(e));
        case ExprKind::Asm:
            return asm_expr(as<ast::AsmExpr>(e));
        case ExprKind::Old: {
            hir::Expr& o = node(hir::ExprKind::Old, e);
            o.kids = {expr(*as<ast::OldExpr>(e).inner)};
            return &o;
        }
        case ExprKind::Index: {
            const auto& i = as<ast::IndexExpr>(e);
            hir::Expr& h = node(hir::ExprKind::Index, e);
            h.kids = {expr(*i.base), expr(*i.index)};
            return &h;
        }
        case ExprKind::Array: {
            hir::Expr& h = node(hir::ExprKind::Array, e);
            for (const ast::Expr* x : as<ast::ArrayExpr>(e).elems) {
                h.kids.push_back(expr(*x));
            }
            return &h;
        }
        case ExprKind::Repeat: {
            hir::Expr& h = node(hir::ExprKind::Repeat, e);
            h.kids = {expr(*as<ast::RepeatExpr>(e).value)};
            h.value =
                typing_->types[h.type].kind == TypeKind::Array ? typing_->types[h.type].len : 0;
            return &h;
        }
        case ExprKind::Quant:
            return quantifier(e, as<ast::QuantExpr>(e));
        case ExprKind::SelfValue:
            return name(e);
        case ExprKind::StructLit:
            return struct_literal(e, as<ast::StructLitExpr>(e));
        case ExprKind::Match:
            return match(e, as<ast::MatchExpr>(e));
        case ExprKind::Try:
            return try_expr(e, as<ast::TryExpr>(e));
        case ExprKind::Error:
            return &node(hir::ExprKind::Opaque, e);
        }
        return &node(hir::ExprKind::Opaque, e);
    }

    // The value of `b'a'`, `b'\n'` or `b'\x41'` (keel-lexical(7) escapes).
    static std::uint64_t byte_value(std::string_view text) {
        const std::string_view body = text.substr(2, text.size() >= 3 ? text.size() - 3 : 0);
        if (body.size() < 2 || body[0] != '\\') {
            return body.empty() ? 0 : static_cast<unsigned char>(body[0]);
        }
        switch (body[1]) {
        case 'n':
            return '\n';
        case 't':
            return '\t';
        case 'r':
            return '\r';
        case '0':
            return 0;
        case 'x': {
            std::uint64_t v = 0;
            for (const char c : body.substr(2)) {
                v = v * 16 + static_cast<std::uint64_t>(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
            }
            return v;
        }
        default:
            return static_cast<unsigned char>(body[1]); // \\ \' \"
        }
    }

    const hir::Expr* int_literal(const ast::Expr& e, const ast::LitExpr& lit, bool negative) {
        hir::Expr& h = node(hir::ExprKind::Int, e);
        const Literal value = parse_int(names_->str(lit.text));
        h.value = value.value;
        h.negative = negative && value.value != 0;
        return &h;
    }

    const hir::Expr* name(const ast::Expr& e) {
        if (const auto v = variant_of(e)) { // `None`, a bare `Empty`
            return variant(e, *v, {});
        }
        const resolve::Use* use = r_->use_of(&e);
        if (use != nullptr && use->def.valid() && predicate_self_.valid() &&
            r_->defs[use->def].kind == resolve::DefKind::Field) {
            return bare_field(e, use->def); // `lo` in `invariant lo <= hi`: self.lo
        }
        if (use != nullptr && use->def.valid() &&
            r_->defs[use->def].kind == resolve::DefKind::ConstParam) { // KEEL-125
            return const_param(e, use->def);
        }
        if (use != nullptr && use->def.valid()) {
            if (const auto it = locals_.find(use->def); it != locals_.end()) {
                hir::Expr& l = node(hir::ExprKind::Local, e);
                l.local = it->second;
                return &l;
            }
            hir::Expr& i = node(hir::ExprKind::Item, e);
            i.def = use->def;
            i.text = r_->defs[use->def].name; // for dumps
            return &i;
        }
        return &node(hir::ExprKind::Opaque, e); // not resolved: rejected by the checker
    }

    // `N` of `const N: usize` in an instance: its number, a usize literal (keel-generics(7)).
    const hir::Expr* const_param(const ast::Expr& e, resolve::DefId def) {
        const auto p = typing_->const_params.find(def);
        const TypeId n = p == typing_->const_params.end() ? TypeId{} : subst(p->second);
        if (!n.valid() || typing_->types[n].kind != TypeKind::Const) {
            return &node(hir::ExprKind::Opaque, e); // outside an instance: never lowered
        }
        hir::Expr& h = node(hir::ExprKind::Int, e);
        h.value = typing_->types[n].len;
        return &h;
    }

    const hir::Expr* unary(const ast::Expr& e, const ast::UnaryExpr& u) {
        if (u.op == ast::UnOp::Neg && u.operand->kind == ExprKind::Int) {
            return int_literal(e, as<ast::LitExpr>(*u.operand), true); // -128 is one literal
        }
        hir::Expr& h = node(hir::ExprKind::Unary, e);
        h.unop = u.op;
        h.kids = {expr(*u.operand)};
        return &h;
    }

    // `forall i in lo..hi: P`, `exists (x: T, y: U): P` (KEEL-037). The binders are spec locals.
    const hir::Expr* quantifier(const ast::Expr& e, const ast::QuantExpr& q) {
        hir::Expr& h = node(hir::ExprKind::Quant, e);
        h.is_forall = q.is_forall;
        if (q.range != nullptr) {
            h.range = expr(*q.range);
            h.binders.push_back(local(&q, q.var.name, q.var.span, hir::Mode::Spec, false));
        }
        for (const ast::Param& p : q.typed) {
            h.binders.push_back(local(&p, p.name.name, p.span, hir::Mode::Spec, false));
        }
        if (q.trigger != nullptr) {
            h.trigger = expr(*q.trigger);
        }
        h.kids = {expr(*q.body)};
        return &h;
    }

    // `u32.MAX` and `u32.MIN` become their values, `a.len` a Len; other fields are KEEL-026's.
    const hir::Expr* field(const ast::Expr& e, const ast::FieldExpr& f) {
        const TypeId t = type_of(e);
        const std::string_view member = names_->str(f.field.name);
        if (is_std_io(*f.base, *r_, *names_) && std_io_function(member)) {
            hir::Expr& h = node(hir::ExprKind::Builtin, e); // std.io(3), W1
            h.text = f.field.name;
            return &h;
        }
        if (const resolve::Use* u = r_->use_of(&e);
            u != nullptr && u->def.valid() && r_->defs[u->def].kind != resolve::DefKind::Variant) {
            return name(e); // `geom.area`: an item of an imported module (KEEL-025)
        }
        if (const auto v = variant_of(e)) { // `Shape.Empty`
            return variant(e, *v, {});
        }
        if (const auto fn = typing_->targets.find(&f); fn != typing_->targets.end()) { // `Ring.new`
            hir::Expr& i = node(hir::ExprKind::Item, e);
            i.def = fn->second;
            i.text = r_->defs[fn->second].name;
            return &i;
        }
        if (const hir::Adt* a = struct_of(type_of(*f.base))) {
            for (std::size_t i = 0; i < a->fields.size(); ++i) {
                if (a->fields[i].name == f.field.name) {
                    hir::Expr& h = node(hir::ExprKind::Field, e);
                    h.kids = {expr(*f.base)};
                    h.value = i;
                    h.def = a->fields[i].def;
                    h.text = f.field.name;
                    return &h;
                }
            }
        }
        if (member == "len" && is_sequence(type_of(*f.base))) {
            hir::Expr& h = node(hir::ExprKind::Len, e);
            h.kids = {expr(*f.base)};
            return &h;
        }
        if (typing_->types[t].kind != TypeKind::Int || (member != "MIN" && member != "MAX") ||
            f.base->kind != ExprKind::Name) {
            return &node(hir::ExprKind::Opaque, e);
        }
        const IntInfo info = int_info(typing_->types[t].int_kind);
        hir::Expr& h = node(hir::ExprKind::Int, e);
        const unsigned value_bits = info.is_signed ? info.bits - 1 : info.bits;
        if (member == "MAX") {
            h.value = value_bits == 64 ? UINT64_MAX : (std::uint64_t{1} << value_bits) - 1;
        } else if (info.is_signed) {
            h.value = std::uint64_t{1} << value_bits; // -2^(bits-1)
            h.negative = true;
        }
        return &h;
    }

    [[nodiscard]] bool is_sequence(TypeId t) const {
        while (typing_->types[t].kind == TypeKind::Ref) {
            t = typing_->types[t].params[0];
        }
        const TypeKind k = typing_->types[t].kind;
        return k == TypeKind::Array || k == TypeKind::Slice || k == TypeKind::Str ||
               k == TypeKind::Seq || k == TypeKind::Set ||
               k == TypeKind::Map; // `.len` (KEEL-096; a map's, KEEL-095)
    }

    // An operation of seq, set or map (std.spec(3)): a method's receiver first, then its
    // arguments; a type function's arguments alone.
    const hir::Expr* spec_op(const ast::Expr& e, const ast::CallExpr& c, hir::SpecOp op) {
        hir::Expr& h = node(hir::ExprKind::SpecOp, e);
        h.value = static_cast<std::uint64_t>(op);
        const bool constructor = op == hir::SpecOp::SeqEmpty || op == hir::SpecOp::SeqOf ||
                                 op == hir::SpecOp::SetEmpty || op == hir::SpecOp::MapEmpty;
        if (!constructor) {
            h.kids.push_back(expr(*as<ast::FieldExpr>(*c.callee).base));
        }
        for (const ast::Expr* a : c.args) {
            h.kids.push_back(expr(*a));
        }
        return &h;
    }

    // ---- Structs, enums and match (KEEL-026)

    // A field named bare in its struct's invariant: a Field of the predicate's `self`.
    const hir::Expr* bare_field(const ast::Expr& e, resolve::DefId field) {
        const hir::LocalId self = predicate_self_;
        hir::Expr& read =
            out_->expr(hir::ExprKind::Local, (*out_)[self].type, hir::Mode::Spec, e.span);
        read.local = self;
        hir::Expr& h = node(hir::ExprKind::Field, e);
        h.kids = {&read};
        h.def = field;
        h.text = r_->defs[field].name;
        if (const hir::Adt* a = struct_of((*out_)[self].type)) {
            for (std::size_t i = 0; i < a->fields.size(); ++i) {
                if (a->fields[i].def == field) {
                    h.value = i;
                }
            }
        }
        return &h;
    }

    // The struct `t` is (through references), if it is one.
    [[nodiscard]] const hir::Adt* struct_of(TypeId t) const {
        while (typing_->types[t].kind == TypeKind::Ref) {
            t = typing_->types[t].params[0];
        }
        const hir::Type& x = typing_->types[t];
        if (x.kind != TypeKind::Adt) {
            return nullptr;
        }
        const auto it = out_->adts.find(x.def);
        return it == out_->adts.end() || it->second.is_enum ? nullptr : &it->second;
    }

    // The variant a name, field or callee names: as the checker decided, or as resolved.
    [[nodiscard]] std::optional<resolve::DefId> variant_of(const ast::Expr& e) const {
        if (const auto it = typing_->targets.find(&e); it != typing_->targets.end()) {
            return r_->defs[it->second].kind == resolve::DefKind::Variant
                       ? std::optional(it->second)
                       : std::nullopt;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::size_t variant_index(resolve::DefId v) const {
        const auto it = out_->adts.find(r_->defs[v].parent);
        if (it != out_->adts.end()) {
            for (std::size_t i = 0; i < it->second.variants.size(); ++i) {
                if (it->second.variants[i].def == v) {
                    return i;
                }
            }
        }
        return 0;
    }

    const hir::Expr* variant(const ast::Expr& e, resolve::DefId v,
                             std::span<const ast::Expr* const> args) {
        hir::Expr& h = node(hir::ExprKind::Variant, e);
        h.def = v;
        h.value = variant_index(v);
        h.text = r_->defs[v].name;
        for (const ast::Expr* a : args) {
            h.kids.push_back(expr(*a));
        }
        return &h;
    }

    // `r.m(a)` becomes `T.m(self, a)`, `self` borrowed as the method takes it (keel-functions(7)).
    const hir::Expr* method_call(const ast::Expr& e, const ast::CallExpr& c, const MethodCall& m) {
        hir::Expr& h = node(hir::ExprKind::Call, e);
        const auto& f = as<ast::FieldExpr>(*c.callee);
        hir::Expr& callee = node(hir::ExprKind::Item, *c.callee);
        callee.def = m.method;
        callee.text = r_->defs[m.method].name;
        callee.type = typing_->types.strip_refinements(raw_def_type(m.method));
        for (const types::TraitImpl& ti : typing_->impls) { // `3u32.cmp(&5)`: std's impl is used
            for (const auto& [name, def] : ti.methods) {
                if (def == m.method && ti.in_std) {
                    use_impl(ti);
                }
            }
        }
        if (const auto inst = typing_->instances.find(&e); inst != typing_->instances.end()) {
            callee.def = instance(m.method, inst->second, c.span); // a generic method: this one
            callee.type = type_of(*c.callee);
        }
        if (const auto tr = typing_->trait_of.find(m.method); tr != typing_->trait_of.end()) {
            // a trait's method on a `T`: the instance's impl of it (KEEL-028)
            if (const auto def = impl_method(tr->second, m.method, type_of(*f.base))) {
                callee.def = *def;
                callee.text = r_->defs[*def].name;
                callee.type = typing_->types.strip_refinements(raw_def_type(*def));
            } else { // still a `T` (a generic struct's own invariant): the trait's, for `T`
                callee.type = for_receiver(callee.type, type_of(*f.base));
            }
        }
        h.kids.push_back(&callee);
        const hir::Expr* receiver = expr(*f.base);
        TypeTable& types = typing_->types;
        const auto deref_once = [&](const hir::Expr* r) -> const hir::Expr* {
            hir::Expr& d =
                out_->expr(hir::ExprKind::Unary, types[r->type].params[0], r->mode, r->span);
            d.unop = ast::UnOp::Deref;
            d.kids = {r};
            return &d;
        };
        if (m.self == ast::SelfKind::Value) {
            while (types[receiver->type].kind == TypeKind::Ref) {
                receiver = deref_once(receiver);
            }
        } else {
            const bool is_mut = m.self == ast::SelfKind::RefMut;
            // `& &T` and deeper: down to one reference
            while (types[receiver->type].kind == TypeKind::Ref &&
                   types[types[receiver->type].params[0]].kind == TypeKind::Ref) {
                receiver = deref_once(receiver);
            }
            if (types[receiver->type].kind != TypeKind::Ref) {
                hir::Expr& b = out_->expr(hir::ExprKind::Unary, types.ref(receiver->type, is_mut),
                                          receiver->mode, receiver->span);
                b.unop = is_mut ? ast::UnOp::RefMut : ast::UnOp::Ref;
                b.kids = {receiver};
                receiver = &b;
            }
        }
        h.kids.push_back(receiver);
        for (const ast::Expr* a : c.args) {
            h.kids.push_back(expr(*a));
        }
        return &h;
    }

    // A trait method's signature with `Self` as the receiver's type, references taken off
    // (KEEL-095): a bound's method called on a `T` that has no instance yet.
    TypeId for_receiver(TypeId sig, TypeId receiver) {
        while (typing_->types[receiver].kind == TypeKind::Ref) {
            receiver = typing_->types[receiver].params[0];
        }
        return typing_->types.substitute(sig, {receiver});
    }

    const hir::Expr* struct_literal(const ast::Expr& e, const ast::StructLitExpr& s) {
        const hir::Adt* a = struct_of(type_of(e));
        if (a == nullptr) {
            return &node(hir::ExprKind::Opaque, e); // rejected by the checker
        }
        hir::Expr& h = node(hir::ExprKind::StructLit, e);
        h.def = a->def;
        h.text = a->name;
        for (const hir::AdtField& f : a->fields) { // in declaration order, whatever was written
            for (const ast::FieldInit& init : s.fields) {
                if (init.name.name == f.name) {
                    h.kids.push_back(expr(*init.value));
                }
            }
        }
        return &h;
    }

    // A type as written, its path only: `Ring`, `Option`, `geom.Point`, `u32`.
    [[nodiscard]] std::string type_text(const ast::Type& t) const {
        if (t.kind != ast::TypeKind::Named) {
            return "t";
        }
        std::string out;
        for (const ast::Ident& seg : as<ast::NamedType>(t).path) {
            out += (out.empty() ? "" : ".") + std::string(names_->str(seg.name));
        }
        return out;
    }

    // ---- Traits (keel-generics(7) TRAITS, KEEL-028)

    // An impl is lowered once: its methods, with its trait's contracts, and its trait's laws for
    // its type. The program's own impls always; std's when the program uses them.
    void use_impl(const types::TraitImpl& ti) {
        if (impls_done_.insert(ti.item).second) {
            impl_queue_.push_back(&ti);
        }
    }

    void impl_body(const types::TraitImpl& ti) {
        const ast::TraitItem& tr = *typing_->traits.at(ti.trait);
        for (const ast::Item* member : ti.item->items) {
            if (member->kind != ast::ItemKind::Fn) {
                continue;
            }
            const auto& f = as<ast::FnItem>(*member);
            for (const ast::Item* tm : tr.items) {
                if (tm->kind == ast::ItemKind::Fn &&
                    as<ast::FnItem>(*tm).name.name == f.name.name) {
                    trait_fn_ = &as<ast::FnItem>(*tm);
                }
            }
            trait_self_ = ti.type;
            fn(f);
            trait_fn_ = nullptr;
        }
        for (const ast::Item* member : tr.items) {
            if (member->kind == ast::ItemKind::Law) {
                trait_law(as<ast::LawItem>(*member), tr, ti);
            }
        }
    }

    // A law of a trait, for one impl: `Self` is the impl's type, its methods the impl's.
    void trait_law(const ast::LawItem& l, const ast::TraitItem& tr, const types::TraitImpl& ti) {
        const resolve::DefId law = r_->decl_of(&l);
        const auto key = std::make_pair(law, std::vector<TypeId>{ti.type});
        if (instances_.contains(key)) {
            return;
        }
        const resolve::DefId id(
            static_cast<resolve::DefId::Raw>(r_->defs.size() + instances_.size()));
        instances_.emplace(key, id);
        generic_of_[id] = law;
        const std::vector<TypeId> saved = std::move(subst_);
        subst_ = {ti.type};
        refined_ = false;
        hir::Function hf;
        hf.def = id;
        hf.name = l.name.name;
        hf.span = ti.item->type->span; // reported at the impl
        hf.mode = hir::Mode::Ghost;
        hf.is_law = true;
        hf.instance = "<" + typing_->types.name(ti.type) + ">";
        hf.instance_args = {ti.type};
        hf.trait_law =
            std::string(names_->str(tr.name.name)) + "." + std::string(names_->str(l.name.name));
        hf.ret = typing_->types.unit();
        for (const ast::Param& p : l.params) {
            hf.params.push_back(local(&p, p.name.name, p.span, hir::Mode::Spec, false));
        }
        hf.ensures.push_back(expr(*l.rule));
        reveals_.clear();
        hf.body = l.proof != nullptr ? block(*l.proof) : nullptr;
        hf.reveals = reveals_;
        // in the impl's module, where its methods are transparent (keel-functions(7))
        const resolve::DefId first =
            ti.item->items.empty() ? resolve::DefId() : r_->decl_of(ti.item->items.front());
        hf.module = first.valid() ? r_->defs[first].module : r_->defs[law].module;
        out_->functions.push_back(std::move(hf));
        subst_ = saved;
    }

    // The impl's method for trait `trait`'s `method` on `receiver` (in the instance's terms).
    std::optional<resolve::DefId> impl_method(resolve::DefId trait, resolve::DefId method,
                                              TypeId receiver) {
        TypeId t = subst(receiver);
        while (typing_->types[t].kind == TypeKind::Ref) {
            t = typing_->types[t].params[0];
        }
        const types::TraitImpl* ti = typing_->impl_of(trait, t);
        if (ti == nullptr) {
            return std::nullopt;
        }
        if (ti->in_std) {
            use_impl(*ti);
        }
        for (const auto& [name, def] : ti->methods) {
            if (name == r_->defs[method].name) {
                return def;
            }
        }
        return std::nullopt;
    }

    // A binary operator: a spec operator on seq, set or map, a trait's (`trait_op`), or the
    // machine's.
    const hir::Expr* binary(const ast::Expr& e, const ast::BinaryExpr& b) {
        if (const auto op = typing_->spec_ops.find(&e); op != typing_->spec_ops.end()) {
            hir::Expr& h = node(hir::ExprKind::SpecOp, e); // `s + t` (KEEL-096)
            h.value = static_cast<std::uint64_t>(op->second);
            h.kids = {expr(*b.lhs), expr(*b.rhs)};
            return &h;
        }
        if (const auto tr = typing_->trait_ops.find(&e); tr != typing_->trait_ops.end()) {
            if (const hir::Expr* call = trait_op(e, b, tr->second)) {
                return call; // `a < b` is `a.cmp(&b) == Less` for a type with `impl Ord`
            }
        }
        hir::Expr& h = node(hir::ExprKind::Binary, e);
        h.binop = b.op;
        h.kids = {expr(*b.lhs), expr(*b.rhs)};
        return &h;
    }

    // `a == b` and `a < b` through Eq and Ord: a call of the instance's `eq` or `cmp` when its type
    // has an impl of its own; null (the machine's) for the integers, bool, str (their std impls
    // agree: KEEL-128), and what `==` compares.
    const hir::Expr* trait_op(const ast::Expr& e, const ast::BinaryExpr& b, resolve::DefId trait) {
        TypeId t = subst(type_of(*b.lhs));
        while (typing_->types[t].kind == TypeKind::Ref) {
            t = typing_->types[t].params[0];
        }
        const TypeKind k = typing_->types[t].kind;
        const types::TraitImpl* ti = typing_->impl_of(trait, t);
        if (k == TypeKind::Int || k == TypeKind::Bool || k == TypeKind::Str || ti == nullptr ||
            ti->methods.empty()) {
            return nullptr;
        }
        const resolve::DefId method = ti->methods.front().second;
        if (ti->in_std) {
            use_impl(*ti);
        }
        TypeTable& types = typing_->types;
        const hir::Mode mode =
            typing_->modes.contains(&e) ? typing_->modes.at(&e) : hir::Mode::Exec;
        const auto borrow = [&](const hir::Expr* x) -> const hir::Expr* {
            hir::Expr& r =
                out_->expr(hir::ExprKind::Unary, types.ref(x->type, false), mode, x->span);
            r.unop = ast::UnOp::Ref;
            r.kids = {x};
            return &r;
        };
        hir::Expr& callee = out_->expr(
            hir::ExprKind::Item, types.strip_refinements(raw_def_type(method)), mode, b.op_span);
        callee.def = method;
        callee.text = r_->defs[method].name;
        const TypeId ret =
            types[callee.type].kind == TypeKind::Fn ? types[callee.type].ret : types.opaque();
        hir::Expr& call = out_->expr(hir::ExprKind::Call, ret, mode, e.span);
        call.kids = {&callee, borrow(expr(*b.lhs)), borrow(expr(*b.rhs))};
        const TypeId boolean = types.boolean();
        if (trait == typing_->eq_trait) { // `==`, or `!=` as `!eq`
            if (b.op == ast::BinOp::Eq) {
                return &call;
            }
            hir::Expr& no = out_->expr(hir::ExprKind::Unary, boolean, mode, e.span);
            no.unop = ast::UnOp::Not;
            no.kids = {&call};
            return &no;
        }
        // `<` is `cmp == Less`, `<=` is `cmp != Greater`, `>` is `cmp == Greater`, `>=` `!= Less`
        const auto ord = out_->adts.find(types[ret].def);
        if (types[ret].kind != TypeKind::Adt || ord == out_->adts.end()) {
            return nullptr;
        }
        const char* want = "Less";
        bool equal = true;
        if (b.op == ast::BinOp::Le) {
            want = "Greater";
            equal = false;
        } else if (b.op == ast::BinOp::Gt) {
            want = "Greater";
        } else if (b.op == ast::BinOp::Ge) {
            equal = false;
        }
        hir::Expr& v = out_->expr(hir::ExprKind::Variant, ret, mode, e.span);
        for (std::size_t i = 0; i < ord->second.variants.size(); ++i) {
            if (names_->str(ord->second.variants[i].name) == want) {
                v.def = ord->second.variants[i].def;
                v.value = i;
                v.text = ord->second.variants[i].name;
            }
        }
        hir::Expr& cmp = out_->expr(hir::ExprKind::Binary, boolean, mode, e.span);
        cmp.binop = equal ? ast::BinOp::Eq : ast::BinOp::Ne;
        cmp.kids = {&call, &v};
        return &cmp;
    }

    // A generic function's callee is its instance for the call's type arguments (KEEL-027).
    const hir::Expr* callee_instance(const ast::CallExpr& c, const hir::Expr& callee) {
        const auto inst = typing_->instances.find(&c);
        if (inst == typing_->instances.end() || callee.kind != hir::ExprKind::Item) {
            return &callee;
        }
        hir::Expr& h = node(hir::ExprKind::Item, *c.callee);
        h.def = instance(callee.def, inst->second, c.span);
        h.text = callee.text;
        h.type = type_of(*c.callee);
        return &h;
    }

    // The program's own generics that nothing instantiated: keel prove names them.
    void note_unused_generics() {
        std::set<resolve::DefId> used;
        for (const auto& [key, id] : instances_) {
            used.insert(key.first);
        }
        for (const resolve::DefId d : generics_seen_) {
            if (!used.contains(d)) {
                out_->unused_generics.push_back(r_->defs[d].name); // keel prove says so
            }
        }
    }

    // `e?` is `match e { Ok(v) => v, Err(x) => { return Err(x) } }`, and the same for `Some` and
    // `None` (keel-control(7) THE ? OPERATOR, KEEL-027): what follows checks, proves and compiles
    // it as such.
    const hir::Expr* try_expr(const ast::Expr& e, const ast::TryExpr& t) {
        const hir::Expr* subject = expr(*t.inner);
        const TypeId st = subject->type;
        const auto adt = out_->adts.find(typing_->types[st].def);
        if (typing_->types[st].kind != TypeKind::Adt || adt == out_->adts.end() ||
            adt->second.variants.size() != 2) {
            return &node(hir::ExprKind::Opaque, e); // reported by the checker
        }
        const std::vector<TypeId> args = typing_->types[st].params;
        const auto& variants = adt->second.variants;
        const std::string_view first = names_->str(variants[0].name);
        const std::size_t ok = first == "Some" || first == "Ok" ? 0 : 1;
        const std::size_t fail = 1 - ok;
        hir::Expr& h = node(hir::ExprKind::Match, e);
        h.kids = {subject};
        const auto bind = [&](TypeId type, hir::Pattern& in) {
            hir::Local l;
            l.type = type;
            l.mode = h.mode;
            l.span = e.span;
            const hir::LocalId id = out_->local(l);
            hir::Pattern& b = out_->pattern(hir::PatternKind::Binding, type, e.span);
            b.local = id;
            in.kids.push_back(&b);
            hir::Expr& read = out_->expr(hir::ExprKind::Local, type, h.mode, e.span);
            read.local = id;
            return &read;
        };
        const auto arm = [&](std::size_t v) -> hir::Pattern& {
            hir::Pattern& p = out_->pattern(hir::PatternKind::Variant, st, e.span);
            p.def = variants[v].def;
            p.index = v;
            return p;
        };
        hir::Pattern& okp = arm(ok);
        const hir::Expr* value = bind(args.empty() ? h.type : args[0], okp);
        hir::Pattern& failp = arm(fail);
        hir::Expr& back = out_->expr(hir::ExprKind::Variant, ret_, h.mode, e.span);
        back.def = variants[fail].def;
        back.value = fail;
        back.text = variants[fail].name;
        if (!variants[fail].payload.empty() && args.size() == 2) { // Err(x)
            back.kids.push_back(bind(args[1], failp));
        }
        hir::Stmt& r = out_->stmt(hir::StmtKind::Return, e.span);
        r.value = &back;
        hir::Expr& leave = out_->expr(hir::ExprKind::Block, typing_->types.never(), h.mode, e.span);
        leave.stmts = {&r};
        h.arms.push_back(hir::Arm{&okp, nullptr, value, e.span});
        h.arms.push_back(hir::Arm{&failp, nullptr, &leave, e.span});
        return &h;
    }

    const hir::Expr* match(const ast::Expr& e, const ast::MatchExpr& m) {
        hir::Expr& h = node(hir::ExprKind::Match, e);
        const hir::Expr* subject = expr(*m.subject);
        h.kids = {subject};
        TypeId t = subject->type;
        while (typing_->types[t].kind == TypeKind::Ref) {
            t = typing_->types[t].params[0];
        }
        for (const ast::Arm& arm : m.arms) {
            hir::Arm ha;
            ha.span = arm.span;
            ha.pattern = pattern(*arm.pattern, t, h.mode);
            ha.guard = arm.guard != nullptr ? expr(*arm.guard) : nullptr;
            ha.body = expr(*arm.body);
            h.arms.push_back(ha);
        }
        return &h;
    }

    // An integer literal pattern's value, negated or not.
    std::pair<std::uint64_t, bool> literal(const ast::Expr& e) {
        if (e.kind == ExprKind::Unary && as<ast::UnaryExpr>(e).op == ast::UnOp::Neg) {
            const std::uint64_t v =
                parse_int(names_->str(as<ast::LitExpr>(*as<ast::UnaryExpr>(e).operand).text)).value;
            return {v, v != 0};
        }
        if (e.kind == ExprKind::Byte) {
            return {byte_value(names_->str(as<ast::LitExpr>(e).text)), false};
        }
        if (e.kind == ExprKind::Bool) {
            return {as<ast::LitExpr>(e).value ? 1 : 0, false};
        }
        if (e.kind == ExprKind::Int) {
            return {parse_int(names_->str(as<ast::LitExpr>(e).text)).value, false};
        }
        return {0, false};
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    // `t` is what the pattern matches: the subject's type with its references stripped (match()),
    // or a payload's or field's type as it is: `Some(x)` on `Option<&u32>` binds a `&u32`.
    const hir::Pattern* pattern(const ast::Pattern& p, TypeId t, hir::Mode mode) {
        using hir::PatternKind;
        const auto wildcard = [&] { return &out_->pattern(PatternKind::Wildcard, t, p.span); };
        switch (p.kind) {
        case ast::PatternKind::Error:
        case ast::PatternKind::Wildcard:
            return wildcard();
        case ast::PatternKind::Binding:
        case ast::PatternKind::Path:
        case ast::PatternKind::Tuple:
            return named_pattern(p, t, mode);
        case ast::PatternKind::Literal: {
            const auto [v, neg] = literal(*as<ast::LiteralPattern>(p).value);
            hir::Pattern& lit = out_->pattern(PatternKind::Literal, t, p.span);
            lit.value = v;
            lit.negative = neg;
            return &lit;
        }
        case ast::PatternKind::Range: {
            const auto& rp = as<ast::RangePattern>(p);
            hir::Pattern& rg = out_->pattern(PatternKind::Range, t, p.span);
            std::tie(rg.value, rg.negative) = literal(*rp.lo);
            std::tie(rg.hi, rg.hi_negative) = literal(*rp.hi);
            rg.inclusive = rp.inclusive;
            return &rg;
        }
        case ast::PatternKind::Struct:
            return struct_pattern(as<ast::StructPattern>(p), t, mode);
        }
        return wildcard();
    }

    // A pattern naming a variant or a const, or a binding.
    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    const hir::Pattern* named_pattern(const ast::Pattern& p, TypeId t, hir::Mode mode) {
        using hir::PatternKind;
        if (const auto v = typing_->targets.find(&p); v != typing_->targets.end()) {
            return variant_pattern(p, v->second, t, mode);
        }
        if (p.kind != ast::PatternKind::Binding) {
            return &out_->pattern(PatternKind::Wildcard, t, p.span); // rejected by the checker
        }
        const resolve::Use* use = r_->use_of(&p);
        if (use != nullptr && use->def.valid() &&
            r_->defs[use->def].kind == resolve::DefKind::Const) {
            const auto* decl = static_cast<const ast::Item*>(r_->defs[use->def].decl);
            if (decl == nullptr) {
                return &out_->pattern(PatternKind::Wildcard, t, p.span);
            }
            const auto [v, neg] = literal(*as<ast::ConstItem>(*decl).value); // its value
            hir::Pattern& lit = out_->pattern(PatternKind::Literal, t, p.span);
            lit.value = v;
            lit.negative = neg;
            return &lit;
        }
        hir::Pattern& b = out_->pattern(PatternKind::Binding, t, p.span);
        const auto& bp = as<ast::BindingPattern>(p);
        b.local = local(&p, bp.name.name, bp.name.span, mode, false);
        return &b;
    }

    // `Point { x, y: 0 }`: one sub-pattern per field, in declaration order.
    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    const hir::Pattern* struct_pattern(const ast::StructPattern& sp, TypeId t, hir::Mode mode) {
        using hir::PatternKind;
        const hir::Adt* a = struct_of(t);
        if (a == nullptr) {
            return &out_->pattern(PatternKind::Wildcard, t, sp.span);
        }
        hir::Pattern& st = out_->pattern(PatternKind::Struct, t, sp.span);
        st.def = a->def;
        for (const hir::AdtField& f : a->fields) {
            const hir::Pattern* kid = nullptr;
            for (const ast::FieldPattern& fp : sp.fields) {
                if (fp.name.name == f.name) {
                    kid = field_pattern(fp, f.type, mode);
                }
            }
            st.kids.push_back(
                kid != nullptr ? kid : &out_->pattern(PatternKind::Wildcard, f.type, sp.span));
        }
        return &st;
    }
    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    const hir::Pattern* field_pattern(const ast::FieldPattern& fp, TypeId t, hir::Mode mode) {
        if (fp.pattern != nullptr) {
            return pattern(*fp.pattern, t, mode);
        }
        hir::Pattern& b = out_->pattern(hir::PatternKind::Binding, t, fp.span); // `{ x }`
        b.local = local(&fp, fp.name.name, fp.name.span, mode, false);
        return &b;
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    const hir::Pattern* variant_pattern(const ast::Pattern& p, resolve::DefId v, TypeId t,
                                        hir::Mode mode) {
        hir::Pattern& h = out_->pattern(hir::PatternKind::Variant, t, p.span);
        h.def = v;
        h.index = variant_index(v);
        const auto it = out_->adts.find(r_->defs[v].parent);
        if (p.kind == ast::PatternKind::Tuple && it != out_->adts.end()) {
            const std::vector<TypeId> payload = it->second.variants[h.index].payload;
            const std::vector<TypeId> args = typing_->types[t].params;
            const auto& tp = as<ast::TuplePattern>(p);
            for (std::size_t i = 0; i < tp.elems.size() && i < payload.size(); ++i) {
                h.kids.push_back(
                    pattern(*tp.elems[i], typing_->types.substitute(payload[i], args), mode));
            }
        }
        return &h;
    }

    // `a < b <= c` becomes `{ let t = b; a < t && t <= c }`: each shared operand evaluated once.
    const hir::Expr* chain(const ast::Expr& e, const ast::ChainExpr& c) {
        std::vector<const hir::Expr*> operands;
        hir::Expr& block = node(hir::ExprKind::Block, e);
        for (std::size_t i = 0; i < c.operands.size(); ++i) {
            const hir::Expr* x = expr(*c.operands[i]);
            if (i == 0 || i + 1 == c.operands.size()) {
                operands.push_back(x);
                continue;
            }
            hir::Local tmp;
            tmp.type = x->type;
            tmp.mode = block.mode;
            tmp.span = x->span;
            const hir::LocalId id = out_->local(tmp);
            hir::Stmt& let = out_->stmt(hir::StmtKind::Let, x->span);
            let.local = id;
            let.value = x;
            block.stmts.push_back(&let);
            hir::Expr& read = out_->expr(hir::ExprKind::Local, x->type, block.mode, x->span);
            read.local = id;
            operands.push_back(&read);
        }
        const TypeId boolean = typing_->types.boolean();
        const hir::Expr* acc = nullptr;
        for (std::size_t i = 0; i < c.ops.size(); ++i) {
            hir::Expr& cmp = out_->expr(hir::ExprKind::Binary, boolean, block.mode, e.span);
            cmp.binop = c.ops[i];
            cmp.kids = {operands[i], operands[i + 1]};
            if (acc == nullptr) {
                acc = &cmp;
                continue;
            }
            hir::Expr& both = out_->expr(hir::ExprKind::Binary, boolean, block.mode, e.span);
            both.binop = ast::BinOp::And;
            both.kids = {acc, &cmp};
            acc = &both;
        }
        block.kids = {acc};
        return &block;
    }

    const hir::Expr* block(const ast::BlockExpr& b) {
        hir::Expr& h = node(hir::ExprKind::Block, b);
        for (const ast::Stmt* s : b.stmts) {
            if (const hir::Stmt* hs = stmt(*s)) {
                h.stmts.push_back(hs);
            }
        }
        if (b.tail != nullptr) {
            const hir::Expr* x = expr(*b.tail);
            if (x->kind == hir::ExprKind::Call && x->mode != hir::Mode::Exec &&
                x->type == typing_->types.unit()) { // a lemma (BUG-0043)
                hir::Stmt& call = out_->stmt(hir::StmtKind::Expr, b.tail->span); // a lemma's
                call.value = x;                                                  // value is ()
                call.mode = hir::Mode::Ghost;
                h.stmts.push_back(&call);
            } else {
                h.kids = {x};
            }
        }
        return &h;
    }

    // ---- Statements

    const hir::Stmt* stmt(const ast::Stmt& s) {
        switch (s.kind) {
        case ast::StmtKind::Let:
        case ast::StmtKind::Var:
            return binding(s);
        case ast::StmtKind::Assign:
            return assign(s, as<ast::AssignStmt>(s));
        case ast::StmtKind::Expr: {
            hir::Stmt& h = out_->stmt(hir::StmtKind::Expr, s.span);
            h.value = expr(*as<ast::ExprStmt>(s).expr);
            h.mode = h.value->kind == hir::ExprKind::Call && h.value->mode != hir::Mode::Exec
                         ? hir::Mode::Ghost // a lemma called as a statement
                         : hir::Mode::Exec;
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::Return: {
            hir::Stmt& h = out_->stmt(hir::StmtKind::Return, s.span);
            const ast::Expr* v = as<ast::ReturnStmt>(s).value;
            h.value = v != nullptr ? expr(*v) : nullptr;
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::Assert: {
            hir::Stmt& h = out_->stmt(hir::StmtKind::Assert, s.span);
            h.value = expr(*as<ast::AssertStmt>(s).cond);
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::Assume: { // keel-trusted(7): believed by the prover, never compiled
            hir::Stmt& h = out_->stmt(hir::StmtKind::Assume, s.span);
            h.value = expr(*as<ast::AssumeStmt>(s).cond);
            h.mode = hir::Mode::Ghost;
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::Trusted: { // a block the prover does not look inside
            hir::Stmt& h = out_->stmt(hir::StmtKind::Expr, s.span);
            const hir::Expr* b = expr(*as<ast::TrustedStmt>(s).body);
            if (b->kind == hir::ExprKind::Block) {
                const_cast<hir::Expr*>(b)->trusted = true; // NOLINT: just built here
            }
            h.value = b;
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::While: {
            const auto& w = as<ast::WhileStmt>(s);
            hir::Stmt& h = out_->stmt(hir::StmtKind::While, s.span);
            h.value = expr(*w.cond);
            for (const ast::LoopClause& c : w.clauses) {
                if (c.kind == ast::LoopClauseKind::Invariant) {
                    h.invariants.push_back(expr(*c.expr));
                } else {
                    h.decreases = expr(*c.expr);
                }
            }
            h.body = expr(*w.body);
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue: {
            hir::Stmt& h = out_->stmt(s.kind == ast::StmtKind::Break ? hir::StmtKind::Break
                                                                     : hir::StmtKind::Continue,
                                      s.span);
            h.origin = &s;
            return &h;
        }
        case ast::StmtKind::For:
            return for_loop(s, as<ast::ForStmt>(s));
        case ast::StmtKind::Reveal: // a proof hint for its function (KEEL-041)
            reveal(s);
            return nullptr;
        case ast::StmtKind::Error:
            return nullptr;
        }
        return nullptr;
    }

    // `reveal f with fuel n`: recorded for the function it is in (`Function::reveals`).
    void reveal(const ast::Stmt& s) {
        const auto& rv = as<ast::RevealStmt>(s);
        const resolve::Use* u = r_->use_of(&s);
        if (u != nullptr && u->def.valid()) {
            unsigned fuel = 1;
            if (rv.fuel.valid()) {
                fuel = 0;
                for (const char c : names_->str(rv.fuel)) {
                    if (c >= '0' && c <= '9' && fuel < 1000) {
                        fuel = fuel * 10 + static_cast<unsigned>(c - '0');
                    }
                }
            }
            reveals_.emplace_back(u->def, std::max(fuel, 1U));
        }
    }

    // ---- `for i in lo..hi` (docs/architecture/05-type-checker.md section 6):
    //
    //     { let start = lo; let end = hi; var i = start
    //       while i < end                                     // i <= end for lo..=hi
    //           invariant i == start || (start <= i && i <= end)  // after: i == end, or start
    //           invariant <the user's>
    //           decreases end - i                             // unless the user gave one
    //       { body }  step { i = i + 1 }                      // lo..=hi: break at end first
    //     }
    //
    // The bounds are evaluated once; the step runs after the body and after `continue`; an
    // inclusive loop stops before its step could overflow (`0u8..=255` ends, it does not wrap).
    const hir::Stmt* for_loop(const ast::Stmt& s, const ast::ForStmt& f) {
        const TypeId r =
            f.range->kind == ExprKind::Binary ? type_of(*f.range) : typing_->types.opaque();
        if (typing_->types[r].kind != TypeKind::Range) {
            hir::Stmt& h = out_->stmt(hir::StmtKind::Opaque, s.span); // rejected by the checker
            h.origin = &s;
            return &h;
        }
        const auto& range = as<ast::BinaryExpr>(*f.range);
        const bool inclusive = range.op == ast::BinOp::RangeIncl;
        const TypeId t = typing_->types[r].params[0];
        const TypeId boolean = typing_->types.boolean();
        const TypeId unit = typing_->types.unit();
        const Span sp = s.span;

        hir::Expr& block = out_->expr(hir::ExprKind::Block, unit, hir::Mode::Exec, sp);
        const auto temp = [&](const hir::Expr* init) {
            hir::Local l;
            l.type = t;
            l.span = sp;
            const hir::LocalId id = out_->local(l);
            hir::Stmt& let = out_->stmt(hir::StmtKind::Let, sp);
            let.local = id;
            let.value = init;
            block.stmts.push_back(&let);
            return id;
        };
        const auto read = [&](hir::LocalId id, hir::Mode mode) -> const hir::Expr* {
            hir::Expr& x = out_->expr(hir::ExprKind::Local, t, mode, sp);
            x.local = id;
            return &x;
        };
        const auto binary = [&](ast::BinOp op, TypeId type, hir::Mode mode, const hir::Expr* l,
                                const hir::Expr* rr) -> const hir::Expr* {
            hir::Expr& x = out_->expr(hir::ExprKind::Binary, type, mode, sp);
            x.binop = op;
            x.kids = {l, rr};
            return &x;
        };
        const hir::LocalId start = temp(expr(*range.lhs));
        const hir::LocalId end = temp(expr(*range.rhs));
        const hir::LocalId i = local(&s, f.var.name, f.var.span, hir::Mode::Exec, true);
        {
            hir::Stmt& let = out_->stmt(hir::StmtKind::Let, sp);
            let.local = i;
            let.value = read(start, hir::Mode::Exec);
            block.stmts.push_back(&let);
        }
        constexpr hir::Mode kExec = hir::Mode::Exec;
        constexpr hir::Mode kSpec = hir::Mode::Spec;

        hir::Stmt& loop = out_->stmt(hir::StmtKind::While, sp);
        loop.origin = &s;
        loop.value = binary(inclusive ? ast::BinOp::Le : ast::BinOp::Lt, boolean, kExec,
                            read(i, kExec), read(end, kExec));
        // With the condition false it says i == end, or i == start for an empty range
        // (keel-control(7) FOR).
        loop.invariants.push_back(binary(
            ast::BinOp::Or, boolean, kSpec,
            binary(ast::BinOp::Eq, boolean, kSpec, read(i, kSpec), read(start, kSpec)),
            binary(ast::BinOp::And, boolean, kSpec,
                   binary(ast::BinOp::Le, boolean, kSpec, read(start, kSpec), read(i, kSpec)),
                   binary(ast::BinOp::Le, boolean, kSpec, read(i, kSpec), read(end, kSpec)))));
        for (const ast::LoopClause& c : f.clauses) {
            if (c.kind == ast::LoopClauseKind::Invariant) {
                loop.invariants.push_back(expr(*c.expr));
            } else {
                loop.decreases = expr(*c.expr);
            }
        }
        if (loop.decreases == nullptr) {
            loop.decreases = binary(ast::BinOp::Sub, typing_->types.math(false), kSpec,
                                    read(end, kSpec), read(i, kSpec)); // spec arithmetic: an int
        }
        loop.body = expr(*f.body);

        hir::Expr& one = out_->expr(hir::ExprKind::Int, t, kExec, sp);
        one.value = 1;
        hir::Stmt& bump = out_->stmt(hir::StmtKind::Assign, sp);
        bump.place = read(i, kExec);
        bump.value = binary(ast::BinOp::Add, t, kExec, read(i, kExec), &one);
        if (!inclusive) {
            loop.step = &bump;
        } else { // { if i == end { break }; i = i + 1 }
            const hir::Stmt& stop = out_->stmt(hir::StmtKind::Break, sp);
            hir::Expr& then = out_->expr(hir::ExprKind::Block, unit, kExec, sp);
            then.stmts = {&stop};
            hir::Expr& test = out_->expr(hir::ExprKind::If, unit, kExec, sp);
            test.kids = {binary(ast::BinOp::Eq, boolean, kExec, read(i, kExec), read(end, kExec)),
                         &then};
            hir::Stmt& check = out_->stmt(hir::StmtKind::Expr, sp);
            check.value = &test;
            hir::Expr& steps = out_->expr(hir::ExprKind::Block, unit, kExec, sp);
            steps.stmts = {&check, &bump};
            hir::Stmt& step = out_->stmt(hir::StmtKind::Expr, sp);
            step.value = &steps;
            loop.step = &step;
        }
        block.stmts.push_back(&loop);

        hir::Stmt& h = out_->stmt(hir::StmtKind::Expr, sp);
        h.value = &block;
        h.origin = &s;
        return &h;
    }

    const hir::Stmt* binding(const ast::Stmt& s) {
        const bool is_let = s.kind == ast::StmtKind::Let;
        const ast::Ident& name = is_let ? as<ast::LetStmt>(s).name : as<ast::VarStmt>(s).name;
        const ast::Expr& init = is_let ? *as<ast::LetStmt>(s).init : *as<ast::VarStmt>(s).init;
        const bool ghost = is_let && as<ast::LetStmt>(s).is_ghost;
        hir::Stmt& h = out_->stmt(hir::StmtKind::Let, s.span);
        h.value = expr(init); // before the local exists: `let x = x` reads the outer x
        h.local =
            local(&s, name.name, name.span, ghost ? hir::Mode::Ghost : hir::Mode::Exec, !is_let);
        h.origin = &s;
        return &h;
    }

    // `x op= e` becomes `x = x op e`.
    const hir::Stmt* assign(const ast::Stmt& s, const ast::AssignStmt& a) {
        static constexpr std::array<ast::BinOp, 11> kOps = {
            ast::BinOp::Add,    ast::BinOp::Add, ast::BinOp::Sub,    ast::BinOp::Mul,
            ast::BinOp::Div,    ast::BinOp::Rem, ast::BinOp::BitAnd, ast::BinOp::BitOr,
            ast::BinOp::BitXor, ast::BinOp::Shl, ast::BinOp::Shr};
        hir::Stmt& h = out_->stmt(hir::StmtKind::Assign, s.span);
        h.origin = &s;
        h.place = expr(*a.place);
        const hir::Expr* root = h.place; // what the place is an element of, or points into
        while (root->kind == hir::ExprKind::Index || root->kind == hir::ExprKind::Field ||
               (root->kind == hir::ExprKind::Unary && root->unop == ast::UnOp::Deref)) {
            root = root->kids[0];
        }
        if (root->kind == hir::ExprKind::Opaque) {
            h.kind = hir::StmtKind::Opaque; // rejected by the checker
            return &h;
        }
        const hir::Expr* value = expr(*a.value);
        if (a.op == ast::AssignOp::Set) {
            h.value = value;
            return &h;
        }
        const hir::Expr* read =
            h.place; // a place read twice: a[i] += 1 reads a[i] (keel-control(7))
        if (h.place->kind == hir::ExprKind::Local) {
            hir::Expr& copy =
                out_->expr(hir::ExprKind::Local, h.place->type, h.place->mode, h.place->span);
            copy.local = h.place->local;
            read = &copy;
        }
        hir::Expr& op = out_->expr(hir::ExprKind::Binary, h.place->type, h.place->mode, s.span);
        op.binop = kOps.at(static_cast<std::size_t>(a.op));
        op.kids = {read, value};
        h.value = &op;
        return &h;
    }

    const resolve::Resolution* r_;
    const Interner* names_;
    Typing* typing_;
    hir::Module* out_;
    std::unordered_map<resolve::DefId, hir::LocalId> locals_;
    bool refined_ = false; // the current function uses a refinement the prover cannot place (W4)
    std::vector<std::pair<resolve::DefId, unsigned>> reveals_; // in the current body (KEEL-041)
    // KEEL-090: generic instances
    std::map<std::pair<resolve::DefId, std::vector<TypeId>>, resolve::DefId> instances_;
    std::unordered_map<resolve::DefId, resolve::DefId> generic_of_; // instance -> generic
    std::vector<Pending> pending_;
    Span origin_; // in an instance: the call in code that is not generic that led to it
    std::vector<TypeId> subst_; // the instance being lowered: its type arguments
    bool generic_impl_ = false;
    TypeId ret_; // the function being lowered returns it
    std::unordered_map<const ast::Item*, const ast::ImplItem*> impl_of_fn_; // BUG-0040
    // KEEL-028
    std::set<const ast::ImplItem*> impls_done_;
    std::vector<const types::TraitImpl*> impl_queue_;
    const ast::FnItem* trait_fn_ = nullptr; // an impl's method being lowered: its trait's
    TypeId trait_self_;                     // and the impl's type
    DiagSink* diags_;
    std::size_t depth_ = 0;                     // of the instance being lowered (0: not generic)
    bool too_deep_ = false;                     // said once
    std::vector<resolve::DefId> generics_seen_; // the program's own generic functions
    bool nested_in_fields_ = false;
    hir::LocalId predicate_self_; // lowering an invariant or a `where`: its self (KEEL-040)
    std::unordered_map<resolve::DefId, resolve::DefId> self_of_; // struct or alias -> its self
};
// NOLINTEND(misc-no-recursion)

} // namespace

namespace {

std::optional<std::int64_t> arithmetic(ast::BinOp op, std::int64_t a, std::int64_t b) {
    std::int64_t r = 0;
    if (op == ast::BinOp::Add) {
        return __builtin_add_overflow(a, b, &r) ? std::nullopt : std::optional(r);
    }
    if (op == ast::BinOp::Sub) {
        return __builtin_sub_overflow(a, b, &r) ? std::nullopt : std::optional(r);
    }
    if (op == ast::BinOp::Mul) {
        return __builtin_mul_overflow(a, b, &r) ? std::nullopt : std::optional(r);
    }
    if (op == ast::BinOp::Div || op == ast::BinOp::Rem) {
        if (b == 0) {
            return std::nullopt;
        }
        return op == ast::BinOp::Div ? a / b : a % b;
    }
    return std::nullopt;
}

std::optional<bool> comparison_value(ast::BinOp op, std::int64_t a, std::int64_t b) {
    switch (op) {
    case ast::BinOp::Eq:
        return a == b;
    case ast::BinOp::Ne:
        return a != b;
    case ast::BinOp::Lt:
        return a < b;
    case ast::BinOp::Le:
        return a <= b;
    case ast::BinOp::Gt:
        return a > b;
    case ast::BinOp::Ge:
        return a >= b;
    case ast::BinOp::And:
        return a != 0 && b != 0;
    case ast::BinOp::Or:
        return a != 0 || b != 0;
    case ast::BinOp::Iff:
    case ast::BinOp::Implies:
    case ast::BinOp::BitOr:
    case ast::BinOp::BitXor:
    case ast::BinOp::BitAnd:
    case ast::BinOp::Shl:
    case ast::BinOp::Shr:
    case ast::BinOp::Range:
    case ast::BinOp::RangeIncl:
    case ast::BinOp::Add:
    case ast::BinOp::Sub:
    case ast::BinOp::AddWrap:
    case ast::BinOp::SubWrap:
    case ast::BinOp::Mul:
    case ast::BinOp::Div:
    case ast::BinOp::Rem:
    case ast::BinOp::MulWrap:
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<std::int64_t> compile_time_binary(ast::BinOp op, std::optional<std::int64_t> a,
                                                std::optional<std::int64_t> b) {
    if (!a || !b) {
        return std::nullopt;
    }
    if (const auto c = comparison_value(op, *a, *b)) {
        return *c ? 1 : 0;
    }
    return arithmetic(op, *a, *b);
}

// A value computed when compiling: an integer, or a bool as 0 or 1 (keel-layout(7) STATIC
// CHECKS): literals, consts, size_of and align_of (already literals), arithmetic, comparisons
// and logic.
// NOLINTNEXTLINE(misc-no-recursion)
std::optional<std::int64_t> compile_time(const hir::Module& m, const hir::Expr& e, int depth);

// A const's value, by the const's DefId.
// NOLINTNEXTLINE(misc-no-recursion)
std::optional<std::int64_t> const_value(const hir::Module& m, DefId def, int depth) {
    for (const hir::Const& c : m.consts) {
        if (c.def == def && c.value != nullptr && !c.is_assert) {
            return compile_time(m, *c.value, depth + 1);
        }
    }
    return std::nullopt;
}

// NOLINTNEXTLINE(misc-no-recursion)
std::optional<std::int64_t> compile_time(const hir::Module& m, const hir::Expr& e, int depth) {
    if (depth > 64) {
        return std::nullopt;
    }
    if (e.kind == hir::ExprKind::Int) {
        if (e.value > static_cast<std::uint64_t>(INT64_MAX)) {
            return std::nullopt;
        }
        const auto v = static_cast<std::int64_t>(e.value);
        return e.negative ? -v : v;
    }
    if (e.kind == hir::ExprKind::Bool) {
        return e.value != 0 ? 1 : 0;
    }
    if (e.kind == hir::ExprKind::Item) {
        return const_value(m, e.def, depth);
    }
    if (e.kind == hir::ExprKind::Cast) {
        return compile_time(m, *e.kids[0], depth + 1);
    }
    if (e.kind == hir::ExprKind::Binary) {
        return compile_time_binary(e.binop, compile_time(m, *e.kids[0], depth + 1),
                                   compile_time(m, *e.kids[1], depth + 1));
    }
    if (e.kind != hir::ExprKind::Unary) {
        return std::nullopt;
    }
    const auto a = compile_time(m, *e.kids[0], depth + 1);
    if (!a) {
        return std::nullopt;
    }
    if (e.unop == ast::UnOp::Not) {
        return *a == 0 ? 1 : 0;
    }
    if (e.unop == ast::UnOp::Neg) {
        return -*a;
    }
    return std::nullopt;
}

[[nodiscard]] bool comparison(ast::BinOp op) {
    return op == ast::BinOp::Eq || op == ast::BinOp::Ne || op == ast::BinOp::Lt ||
           op == ast::BinOp::Le || op == ast::BinOp::Gt || op == ast::BinOp::Ge;
}

// `const _ = assert(c)`: T0013 when c is false, with both sides of a false comparison; T0001
// when it cannot be computed when compiling.
void static_assertions(const hir::Module& m, const Interner& names, DiagSink& diags) {
    for (const hir::Const& c : m.consts) {
        if (!c.is_assert || c.value == nullptr) {
            continue;
        }
        const hir::Expr& e = *c.value;
        const auto v = compile_time(m, e, 0);
        if (!v) {
            Diagnostic d(Code::T0001, e.span,
                         "this static assertion cannot be computed when compiling");
            d.with_help("use literals, consts, `size_of::<T>()` and `align_of::<T>()`, with "
                        "arithmetic, comparisons, `&&`, `||` and `!` (keel-layout(7))");
            diags.report(std::move(d));
            continue;
        }
        if (*v != 0) {
            continue;
        }
        std::string what = "static assertion failed";
        if (e.kind == hir::ExprKind::Binary && comparison(e.binop)) {
            const auto l = compile_time(m, *e.kids[0], 0);
            const auto r = compile_time(m, *e.kids[1], 0);
            if (l && r) {
                what += ": `" + std::string(ast::spelling(e.binop)) + "` is false of " +
                        std::to_string(*l) + " and " + std::to_string(*r);
            }
        }
        Diagnostic d(Code::T0013, e.span, what);
        d.with_help("fix the type's layout, or the assertion (keel-layout(7) STATIC CHECKS)");
        (void)names;
        diags.report(std::move(d));
    }
}

} // namespace

hir::Module lower(const ast::Module& module, const resolve::Resolution& resolution,
                  const Interner& names, Typing& typing, DiagSink* diags) {
    hir::Module out;
    out.modules = resolution.modules;
    out.imports = resolution.imports;
    Lowerer(resolution, names, typing, out, diags).module(module);
    out.types = std::move(typing.types); // the HIR owns the types from here on
    hir::close_instances(out);           // every instance's field types (KEEL-125)
    // keel-layout(7): size_of and align_of, now that every Adt is known; then the static
    // assertions, which may read them.
    for (const hir::Module::LayoutLiteral& q : out.layout_literals) {
        const auto l = hir::layout(out, q.type);
        if (l) {
            q.expr->value = q.align ? l->align : l->size;
        } else {
            q.expr->value = 0;
        }
        if (!l && q.instance_at && diags != nullptr) { // the checker saw only a type parameter
            Diagnostic d(Code::T0001, q.instance_at,
                         "this call asks `" + std::string(q.align ? "align_of" : "size_of") +
                             "` of `" + out.types.name(q.type) + "`, which has no C layout");
            d.with_help("its generic code measures a type argument; pass integers, `bool`, raw "
                        "pointers, arrays of them, @repr(C) types or `Reg`s (keel-layout(7))");
            diags->report(std::move(d));
        }
    }
    if (diags != nullptr) {
        static_assertions(out, names, *diags);
    }
    // keel-trusted(7) EXTERN C: C's call of an export checks each `requires` at run time, so
    // each must be a condition compiled code can compute.
    for (const hir::Function& f : out.functions) {
        if (f.export_name.empty() || diags == nullptr) {
            continue;
        }
        for (const hir::Expr* r : f.requires_) {
            if (r != nullptr && !hir::runnable(out, *r)) {
                Diagnostic d(Code::T0001, r->span,
                             "`" + f.export_name +
                                 "` cannot check this `requires` when C calls it");
                d.with_help("C's calls are checked at run time: compare parameters, "
                            "constants, fields and `.len` with `==`, `!=`, `<`, `<=`, `>`, `>=`, "
                            "`&&`, `||` and `!`, without arithmetic or calls (keel-trusted(7))");
                diags->report(std::move(d));
            }
        }
    }
    return out;
}

} // namespace keel::types
