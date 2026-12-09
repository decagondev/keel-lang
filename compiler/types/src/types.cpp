// Includes its own public header first, which proves the header is self-contained.
#include "keel/types.h"

#include "builtins.h"
#include "exhaust.h"
#include "literal.h"
#include "modes.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>

// The type checker core (KEEL-021): bidirectional checking of the W1 language. `check(e, T)`
// pushes an expected type down (literals take it); `infer(e)` pulls one up. Every rule is in
// keel-types(7) TYPE CHECKING. Constructs a later ticket types are Opaque here: they are walked, so
// mistakes inside them are found, but they are checked against nothing.

namespace keel::types {

std::optional<TypeId> Typing::type_of(const ast::Expr& e) const {
    const auto it = exprs.find(&e);
    return it == exprs.end() ? std::nullopt : std::optional<TypeId>(it->second);
}

const TraitImpl* Typing::impl_of(resolve::DefId trait, TypeId type) const {
    TypeId t = type;
    while (types[t].kind == TypeKind::Refined) {
        t = types[t].params[0];
    }
    for (const TraitImpl& i : impls) {
        if (i.trait == trait && i.type == t) {
            return &i;
        }
    }
    return nullptr;
}

namespace {

using ast::as;
using ast::BinOp;
using ast::ExprKind;
using resolve::DefKind;

bool is_arith(BinOp op) {
    return op == BinOp::Add || op == BinOp::Sub || op == BinOp::Mul || op == BinOp::Div ||
           op == BinOp::Rem || op == BinOp::AddWrap || op == BinOp::SubWrap ||
           op == BinOp::MulWrap || op == BinOp::BitAnd || op == BinOp::BitOr || op == BinOp::BitXor;
}
bool is_wrapping(BinOp op) {
    return op == BinOp::AddWrap || op == BinOp::SubWrap || op == BinOp::MulWrap;
}
bool is_shift(BinOp op) {
    return op == BinOp::Shl || op == BinOp::Shr;
}
bool is_logic(BinOp op) {
    return op == BinOp::And || op == BinOp::Or || op == BinOp::Implies || op == BinOp::Iff;
}
bool is_equality(BinOp op) {
    return op == BinOp::Eq || op == BinOp::Ne;
}
bool is_range(BinOp op) {
    return op == BinOp::Range || op == BinOp::RangeIncl;
}

// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
class Checker {
    struct Bounds { // keel-generics(7) BOUNDS (KEEL-027, KEEL-028)
        bool eq = false;
        bool ord = false;
        bool copy = false;
        bool integer = false;  // `T: Int`: a machine integer type (std.num(3), KEEL-091)
        bool is_const = false; // `const N: usize`: a length, not a type (KEEL-125)
        std::vector<resolve::DefId> traits; // every trait with methods (std.core's Eq and Ord too)
    };
    struct Generic {                // a generic function: its type parameters, its impl's first
        std::vector<Bounds> bounds; // per parameter
        std::size_t outer = 0;      // how many are its impl's
        std::string name;
    };

  public:
    Checker(const resolve::Resolution& r, const Interner& names, DiagSink& diags, Typing& out)
        : r_(&r), names_(&names), diags_(&diags), out_(&out), t_(&out.types) {}

    void module(const ast::Module& m) {
        prelude(); // Option, Result, Ordering (keel-types(7) ENUMS)
        for (const ast::Item* it : m.items) {
            if (!ast::has_errors(*it, *names_)) {
                declare(*it);
                read_layout(*it);
            }
        }
        for (const ast::Item* it : m.items) { // traits first: an impl is checked against its trait
            if (it->kind == ast::ItemKind::Trait && !ast::has_errors(*it, *names_)) {
                trait_signatures(as<ast::TraitItem>(*it));
            }
        }
        for (const ast::Item* it : m.items) {
            if (it->kind != ast::ItemKind::Trait && !ast::has_errors(*it, *names_)) {
                signature(*it);
            }
        }
        ord_needs_eq();
        sized(m);
        adt_bounds_met();
        for (const ast::Item* it : m.items) {
            if (!ast::has_errors(*it, *names_)) {
                body(*it);
            }
        }
        adt_bounds_met();                      // the types written in bodies
        for (const auto& [def, l] : layout_) { // keel-layout(7): into the HIR's Adt
            if (const auto a = adts_.find(def); a != adts_.end()) {
                a->second.repr_c = l.repr_c;
                a->second.packed = l.packed;
                a->second.align = l.align;
            }
        }
        out_->adts = adts_;
    }

  private:
    // ---- Types written in the source

    TypeId lower(const ast::Type& t) {
        switch (t.kind) {
        case ast::TypeKind::Named:
            return named_type(t);
        case ast::TypeKind::ConstArg:
            report(Code::T0001, t.span, "a number is not a type",
                   std::string("a number is a const argument, in `Buf<64>` or `f::<64>()` "
                               "(keel-generics(7) Const parameters)"));
            return t_->error();
        case ast::TypeKind::Ref: {
            const auto& r = as<ast::RefType>(t);
            return t_->ref(lower(*r.inner), r.is_mut);
        }
        case ast::TypeKind::Ptr: {
            const auto& r = as<ast::PtrType>(t);
            return t_->ptr(lower(*r.inner), r.is_mut);
        }
        case ast::TypeKind::Array: {
            const auto& a = as<ast::ArrayType>(t);
            const TypeId elem = lower(*a.elem);
            const auto len = length(*a.len);
            return len ? t_->array_of(elem, *len) : t_->error();
        }
        case ast::TypeKind::Slice:
            return t_->slice(lower(*as<ast::SliceType>(t).elem));
        case ast::TypeKind::Never:
            return t_->never();
        case ast::TypeKind::Unit:
            return t_->unit();
        case ast::TypeKind::Error:
            return t_->error();
        }
        return t_->error();
    }

    // An array's length, as a type: an integer literal or a `const` whose value is one, a
    // Const; or a generic's const parameter, its Param (keel-types(7), KEEL-125).
    std::optional<TypeId> length(const ast::Expr& e) {
        (void)check(e, t_->integer(IntKind::Usize));
        if (e.kind == ExprKind::Name) {
            if (const auto p = const_param(e)) {
                return p;
            }
        }
        if (const auto v = const_value(e)) {
            return t_->constant(*v);
        }
        report(Code::T0001, e.span,
               "an array's length must be an integer literal, a `const` or a const parameter",
               e.kind == ExprKind::Binary
                   ? std::optional<std::string>("a const parameter is a length on its own: "
                                                "`N + 1` is not one (keel-generics(7))")
                   : std::nullopt);
        return std::nullopt;
    }
    // The value of an integer literal, or of a `const` whose value is one.
    std::optional<std::uint64_t> const_value(const ast::Expr& e) const {
        const ast::Expr* x = &e;
        if (x->kind == ExprKind::Name) {
            const resolve::Use* use = r_->use_of(x);
            if (use != nullptr && use->def.valid() && r_->defs[use->def].kind == DefKind::Const &&
                r_->defs[use->def].decl != nullptr) {
                x = as<ast::ConstItem>(*static_cast<const ast::Item*>(r_->defs[use->def].decl))
                        .value;
            }
        }
        if (x->kind == ExprKind::Int) {
            const Literal v = parse_int(names_->str(as<ast::LitExpr>(*x).text));
            if (!v.overflow) {
                return v.value;
            }
        }
        return std::nullopt;
    }
    // A name of a const parameter: its Param.
    std::optional<TypeId> const_param(const ast::Expr& e) const {
        const resolve::Use* use = r_->use_of(&e);
        if (use == nullptr || !use->def.valid() || r_->defs[use->def].kind != DefKind::ConstParam) {
            return std::nullopt;
        }
        const auto p = type_params_.find(use->def);
        return p == type_params_.end() ? std::nullopt : std::optional(p->second);
    }

    // A type argument, or a const one (KEEL-125): `64`, a `const`'s name or a const parameter's
    // is a length; anything else a type.
    TypeId lower_arg(const ast::Type& t) {
        if (t.kind == ast::TypeKind::ConstArg) {
            if (const auto v = const_value(*as<ast::ConstArgType>(t).value)) {
                return t_->constant(*v);
            }
            report(Code::T0001, t.span, "this number does not fit `usize`");
            return t_->error();
        }
        if (t.kind == ast::TypeKind::Named && as<ast::NamedType>(t).args.empty()) {
            const resolve::Use* use = r_->use_of(&t);
            if (use != nullptr && use->def.valid() && !use->deferred) {
                const resolve::Def& d = r_->defs[use->def];
                if (d.kind == DefKind::ConstParam) {
                    const auto p = type_params_.find(use->def);
                    return p == type_params_.end() ? t_->opaque() : p->second;
                }
                if (d.kind == DefKind::Const && d.decl != nullptr) {
                    return const_argument(d, t.span);
                }
            }
        }
        return lower(t);
    }
    // A named `const` as a const argument: its value, when it is a `usize` (`Buf<SIZE>`).
    TypeId const_argument(const resolve::Def& d, Span at) {
        const auto& c = as<ast::ConstItem>(*static_cast<const ast::Item*>(d.decl));
        const TypeId ct = c.type != nullptr ? t_->base(lower(*c.type)) : t_->error();
        if (!lenient(ct) && ct != t_->integer(IntKind::Usize)) {
            report(Code::T0001, at,
                   "`" + std::string(names_->str(d.name)) + "` is a `" + t_->name(ct) +
                       "`: a const argument is a `usize`",
                   std::string("declare it `: usize`"));
            return t_->error();
        }
        if (const auto v = const_value(*c.value)) {
            return t_->constant(*v);
        }
        report(Code::T0001, at,
               "`" + std::string(names_->str(d.name)) +
                   "` is not an integer: a const argument is a `usize`");
        return t_->error();
    }

    // Is this argument a length: a Const, or one of the generic's const parameters?
    [[nodiscard]] bool is_length(TypeId t) const {
        const Type& x = (*t_)[t];
        return x.kind == TypeKind::Const ||
               (x.kind == TypeKind::Param && x.len < const_slots_.size() && const_slots_[x.len]);
    }
    // A type argument where a const parameter is, or a length where a type parameter is: T0001.
    bool argument_kind(TypeId arg, bool is_const, Span at) {
        if (lenient(arg) || is_length(arg) == is_const) {
            return true;
        }
        if (is_const) {
            report(Code::T0001, at,
                   "expected a length for a const parameter, found the type `" + t_->name(arg) +
                       "`",
                   std::string("write a number or a `usize` const (keel-generics(7))"));
        } else {
            report(Code::T0001, at, "expected a type, found the length `" + t_->name(arg) + "`",
                   std::string("a length goes where a const parameter is (keel-generics(7))"));
        }
        return false;
    }

    // `Ring`, `Option<u32>`: the struct or enum with its type arguments, which only the prelude's
    // generic enums take in W3 (keel-types(7) ENUMS).
    TypeId adt_type(resolve::DefId def, const ast::NamedType& t, Span at) {
        const auto it = adts_.find(def);
        if (it == adts_.end()) {
            return t_->opaque();
        }
        const std::string name(names_->str(it->second.name));
        const std::size_t want = it->second.generics;
        if (t.args.size() != want) {
            report(Code::T0001, at,
                   want == 0
                       ? "`" + name + "` takes no type arguments"
                       : "`" + name + "` takes " + std::to_string(want) + " type argument" +
                             (want == 1 ? "" : "s") + ", found " + std::to_string(t.args.size()),
                   want == 0 ? std::optional<std::string>("generic types of your own are W4")
                             : std::nullopt);
            return t_->error();
        }
        std::vector<TypeId> args;
        const std::vector<bool>& consts = adt_consts_[def];
        bool failed = false;
        for (std::size_t i = 0; i < t.args.size(); ++i) {
            args.push_back(lower_arg(*t.args[i]));
            failed = !argument_kind(args.back(), i < consts.size() && consts[i], t.args[i]->span) ||
                     (*t_)[args.back()].kind == TypeKind::Error || failed;
        }
        if (failed) {
            return t_->error(); // said: no `[u8; {error}]` after it
        }
        if (it->second.builtin != hir::Builtin::None && !args.empty() &&
            ((*t_)[args[0]].kind == TypeKind::Unit || (*t_)[args[0]].kind == TypeKind::Never)) {
            report(Code::T0001, t.args.front()->span,
                   "a `" + name + "` of `" + t_->name(args[0]) + "` holds nothing",
                   std::string("count, or use a bool (std.vec(3), std.box(3))"));
            return t_->error();
        }
        if (it->second.builtin == hir::Builtin::Reg && !args.empty() && !register_width(args[0]) &&
            !lenient(args[0]) && !std_param(*t.args.front(), def, args[0])) {
            report(Code::T0001, t.args.front()->span, "a `Reg` of `" + t_->name(args[0]) + "`",
                   std::string("a register is u8, u16, u32 or u64, written out (std.mmio(3))"));
            return t_->error();
        }
        for (std::size_t i = 0; i < args.size(); ++i) { // its bounds (KEEL-095): once all are known
            pending_bounds_.push_back({def, i, args[i], t.args[i]->span, bounds_});
        }
        return t_->adt(def, name, std::move(args));
    }
    // A struct's or enum's instance a literal or constructor builds: its arguments meet its
    // parameters' bounds too (KEEL-095), checked with the written ones.
    TypeId bounded(resolve::DefId def, std::string name, const std::vector<TypeId>& args,
                   Span span) {
        for (std::size_t i = 0; i < args.size(); ++i) {
            pending_bounds_.push_back({def, i, args[i], span, bounds_});
        }
        return t_->adt(def, std::move(name), args);
    }

    // std.mmio(3): a register's width, one volatile access of u8, u16, u32 or u64.
    [[nodiscard]] bool register_width(TypeId t) const {
        const hir::Type& x = (*t_)[t];
        return x.kind == TypeKind::Int &&
               (x.int_kind == IntKind::U8 || x.int_kind == IntKind::U16 ||
                x.int_kind == IntKind::U32 || x.int_kind == IntKind::U64);
    }

    // A type parameter of std.mmio's own, in its `impl<T> Reg<T>`: written in the file that
    // declares Reg (`reg`). Its instances are the program's Regs, each checked where it is written.
    [[nodiscard]] bool std_param(const ast::Type& a, resolve::DefId reg, TypeId t) const {
        return (*t_)[t].kind == TypeKind::Param && a.span.file == r_->defs[reg].span.file;
    }

    // `type Port = u16 where self >= 1024`: a refinement of u16; without `where`, u16 itself.
    TypeId alias_type(resolve::DefId def, Span at) {
        if (const auto it = aliases_.find(def); it != aliases_.end()) {
            return it->second;
        }
        const resolve::Def& d = r_->defs[def];
        if (d.decl == nullptr || resolving_.contains(def)) {
            report(Code::T0001, at,
                   "the type alias `" + std::string(names_->str(d.name)) + "` refers to itself");
            return aliases_[def] = t_->error();
        }
        const auto& al = as<ast::AliasItem>(*static_cast<const ast::Item*>(d.decl));
        resolving_.insert(def);
        const TypeId base = lower(*al.type);
        resolving_.erase(def);
        const TypeId t = al.where == nullptr || lenient(base)
                             ? base
                             : t_->refined(base, def, std::string(names_->str(d.name)));
        return aliases_[def] = t;
    }

    TypeId named_type(const ast::Type& t) {
        const resolve::Use* use = r_->use_of(&t);
        if (use == nullptr || use->deferred) {
            return use == nullptr ? t_->error() : t_->opaque(); // N0001 was reported
        }
        if (!use->def.valid()) {
            return t_->error(); // defined twice: N0002
        }
        const resolve::Def& d = r_->defs[use->def];
        switch (d.kind) {
        case DefKind::BuiltinType:
            return builtin_type(names_->str(d.name), &as<ast::NamedType>(t), use->span);
        case DefKind::Struct:
        case DefKind::Enum:
            return adt_type(use->def, as<ast::NamedType>(t), use->span);
        case DefKind::Alias:
            return alias_type(use->def, use->span);
        case DefKind::TypeParam: {
            const auto p = type_params_.find(use->def);
            return p == type_params_.end() ? t_->opaque() : p->second; // KEEL-090
        }
        case DefKind::ConstParam:
            report(Code::T0001, use->span,
                   "`" + std::string(names_->str(d.name)) +
                       "` is a const parameter, a length: not a type",
                   std::string("use it as an array's length (`[u8; " +
                               std::string(names_->str(d.name)) +
                               "]`), a const argument or a "
                               "value"));
            return t_->error();
        case DefKind::SelfType: { // KEEL-028: a trait's implementing type, or an impl's type
            const auto in = r_->self_types.find(use->def);
            if (in == r_->self_types.end()) {
                return t_->opaque();
            }
            if (in->second->kind == ast::ItemKind::Trait) {
                return t_->param(0, "Self");
            }
            const auto self = impl_self_.find(in->second);
            return self == impl_self_.end() ? t_->opaque() : self->second;
        }
        case DefKind::Import:
            if (names_->str(d.name) == "str") { // `use std.str` names a module, never a type:
                return t_->str();               // `str` stays the type (KEEL-093)
            }
            return t_->opaque(); // KEEL-025, W4
        case DefKind::Trait:
            return t_->opaque(); // KEEL-025, W4
        case DefKind::Fn:
        case DefKind::SpecFn:
        case DefKind::Lemma:
        case DefKind::Law:
        case DefKind::Variant:
        case DefKind::Const:
        case DefKind::Test:
        case DefKind::Param:
        case DefKind::SelfParam:
        case DefKind::Local:
        case DefKind::Field:
        case DefKind::BuiltinFn:
            break;
        }
        report(Code::T0001, use->span,
               "`" + std::string(names_->str(d.name)) + "` is a " +
                   std::string(resolve::kind_name(d.kind)) + ", not a type");
        return t_->error();
    }

    TypeId builtin_type(std::string_view name, const ast::NamedType* written = nullptr,
                        Span at = {}) {
        if (name == "seq" || name == "set" || name == "map") {
            return spec_type(name, written, at);
        }
        if (const auto k = int_kind(name)) {
            return t_->integer(*k);
        }
        if (name == "bool") {
            return t_->boolean();
        }
        if (name == "str") {
            return t_->str();
        }
        if (name == "int" || name == "nat") {
            return t_->math(name == "nat");
        }
        return t_->opaque();
    }

    // `seq<T>`, `set<T>`, `map<K, V>` (std.spec(3), KEEL-096).
    TypeId spec_type(std::string_view name, const ast::NamedType* written, Span at) {
        const std::size_t want = name == "map" ? 2 : 1;
        const std::size_t found = written != nullptr ? written->args.size() : 0;
        if (found != want) {
            report(Code::T0001, at,
                   "`" + std::string(name) + "` takes " + std::to_string(want) + " type argument" +
                       (want == 1 ? "" : "s") + ", found " + std::to_string(found),
                   std::string(name == "map" ? "write `map<K, V>`" : "write `") +
                       (name == "map" ? "" : std::string(name) + "<T>`"));
            return t_->error();
        }
        const TypeId a = lower(*written->args[0]);
        if (name == "seq") {
            return t_->seq(a);
        }
        if (name == "set") {
            return t_->set(a);
        }
        const TypeId b = lower(*written->args[1]);
        return t_->map(a, b);
    }

    // ---- Pass 1: signatures, so a call can come before the function it calls

    // ---- Pass 0: the prelude's enums and this module's structs and enums, so any type can name
    // any other

    void prelude() {
        // The prelude's enums have no declaration: their variants are found by their parent.
        const std::span<const resolve::Def> defs = r_->defs.all();
        for (std::size_t i = 0; i < defs.size(); ++i) {
            const resolve::Def& d = defs[i];
            const resolve::DefId id(static_cast<resolve::DefId::Raw>(i));
            if (d.kind == DefKind::SelfParam && d.decl == nullptr && d.parent.valid()) {
                self_of_[d.parent] = id; // a struct invariant's or alias `where`'s self
            }
            if (d.kind != DefKind::Enum || d.decl != nullptr) {
                continue;
            }
            hir::Adt a;
            a.def = id;
            a.name = d.name;
            a.is_enum = true;
            const std::string_view name = names_->str(d.name);
            if (name == "Option") {
                a.generics = 1;
            } else if (name == "Result") {
                a.generics = 2;
            }
            for (std::size_t j = 0; j < defs.size(); ++j) {
                if (defs[j].kind != DefKind::Variant || defs[j].parent != id) {
                    continue;
                }
                hir::AdtVariant v;
                v.name = defs[j].name;
                v.def = resolve::DefId(static_cast<resolve::DefId::Raw>(j));
                const std::string_view vn = names_->str(v.name);
                if (vn == "Some" || vn == "Ok") {
                    v.payload = {t_->param(0, "T")};
                } else if (vn == "Err") {
                    v.payload = {t_->param(1, "E")};
                }
                a.variants.push_back(std::move(v));
            }
            adts_[id] = std::move(a);
        }
    }

    void declare(const ast::Item& it) {
        if (it.kind == ast::ItemKind::Trait) {
            declare_trait(it);
            return;
        }
        if (it.kind != ast::ItemKind::Struct && it.kind != ast::ItemKind::Enum) {
            return;
        }
        const resolve::DefId id = r_->decl_of(&it);
        if (!id.valid()) {
            return;
        }
        hir::Adt a;
        a.def = id;
        a.is_enum = it.kind == ast::ItemKind::Enum;
        if (a.is_enum) {
            a.name = as<ast::EnumItem>(it).name.name;
            a.generics = as<ast::EnumItem>(it).type_params.size();
        } else {
            a.name = as<ast::StructItem>(it).name.name; // its invariant: lowered (KEEL-040)
            a.generics = as<ast::StructItem>(it).type_params.size();
            a.builtin = builtin_of(it, a.name);
        }
        const auto consts =
            a.is_enum ? as<ast::EnumItem>(it).const_params : as<ast::StructItem>(it).const_params;
        std::vector<bool> kinds(a.generics, false); // before any signature names it (KEEL-125)
        for (const ast::ConstParam& c : consts) {
            if (c.index < kinds.size()) {
                kinds[c.index] = true;
            }
        }
        adt_consts_[id] = std::move(kinds);
        adts_[id] = std::move(a);
    }

    // A `trusted struct` is a type the compiler represents itself: std.vec's Vec and std.box's
    // Box (KEEL-074). Anywhere else, `trusted` is W5's (keel-trusted(7), KEEL-080).
    hir::Builtin builtin_of(const ast::Item& it, Symbol name) {
        if (!it.is_trusted) {
            return hir::Builtin::None;
        }
        const resolve::DefId id = r_->decl_of(&it);
        const std::string& module = r_->modules[r_->defs[id].module];
        const std::string_view n = names_->str(name);
        if (module == "std.vec" && n == "Vec") {
            return hir::Builtin::Vec;
        }
        if (module == "std.box" && n == "Box") {
            return hir::Builtin::Box;
        }
        if (module == "std.mmio" && n == "Reg") {
            return hir::Builtin::Reg;
        }
        report(Code::T0001, it.span, "a `trusted struct` is one of std's own types",
               std::string("trusted code comes with W5 (keel-trusted(7), KEEL-080)"));
        return hir::Builtin::None;
    }

    // ---- Traits (keel-generics(7) TRAITS, KEEL-028)

    void declare_trait(const ast::Item& it) {
        const resolve::DefId def = r_->decl_of(&it);
        if (!def.valid()) {
            return;
        }
        const auto& tr = as<ast::TraitItem>(it);
        out_->traits[def] = &tr;
        for (const ast::Item* member : tr.items) {
            if (const resolve::DefId d = r_->decl_of(member); d.valid()) {
                out_->trait_of[d] = def;
            }
        }
        if (r_->modules[r_->defs[def].module] == "std.core") {
            const std::string_view n = names_->str(tr.name.name);
            if (n == "Eq") {
                out_->eq_trait = def;
            } else if (n == "Ord") {
                out_->ord_trait = def;
            } else if (n == "Drop") {
                out_->drop_trait = def;
            }
        }
    }

    // In a trait, `Self` (parameter 0) is bound by the trait itself; Ord's `Self` is Eq too.
    [[nodiscard]] std::vector<Bounds> self_bounds(resolve::DefId trait) const {
        Bounds b;
        b.traits = {trait};
        b.eq = trait == out_->eq_trait;
        if (trait.valid() && trait == out_->ord_trait) {
            b.ord = b.eq = true;
            if (out_->eq_trait.valid()) {
                b.traits.push_back(out_->eq_trait);
            }
        }
        return {b};
    }

    void trait_signatures(const ast::TraitItem& tr) {
        const resolve::DefId def = r_->decl_of(&tr);
        if (!tr.type_params.empty()) {
            report(Code::T0001, tr.type_params.front().span,
                   "a trait takes no type parameters: generic traits come later",
                   std::string("keel-generics(7) TRAITS"));
        }
        for (const ast::Item* member : tr.items) {
            if (member->kind == ast::ItemKind::Law) {
                continue; // checked with the trait's body (pass 2)
            }
            if (member->kind != ast::ItemKind::Fn) {
                report(Code::T0001, member->span, "a trait holds methods and laws");
                continue;
            }
            const auto& f = as<ast::FnItem>(*member);
            if (f.body != nullptr) {
                report(Code::T0001, f.name.span,
                       "a trait's method is a signature: default bodies come later",
                       std::string("give the body in each `impl` (keel-generics(7) TRAITS)"));
            }
            if (!f.type_params.empty()) {
                report(Code::T0001, f.type_params.front().span,
                       "a trait's method takes no type parameters of its own yet");
            }
            const bool takes_self =
                std::any_of(f.params.begin(), f.params.end(),
                            [](const ast::Param& p) { return p.self_kind != ast::SelfKind::None; });
            if (!takes_self) {
                report(Code::T0001, f.name.span,
                       "a trait's method takes `self`, `&self` or `&mut self`");
            }
            fn_signature(f, t_->param(0, "Self"), 1, self_bounds(def));
        }
    }

    // `impl Trait for Type`: each of the trait's methods once, with its signature and no contract
    // of its own; for a type that is not generic, in the module of the trait or of the type.
    // NOLINTNEXTLINE(readability-function-cognitive-complexity)
    void trait_impl(const ast::ImplItem& im) {
        const resolve::Use* use = r_->use_of(&im);
        const TypeId self = lower(*im.type);
        impl_self_[&im] = self;
        const auto skip_members = [&] {
            for (const ast::Item* member : im.items) {
                if (member->kind == ast::ItemKind::Fn) {
                    fn_signature(as<ast::FnItem>(*member), t_->opaque());
                }
            }
        };
        if (use == nullptr || !use->def.valid() || lenient(self)) {
            skip_members(); // N0001 or N0002 was reported
            return;
        }
        const resolve::DefId trait = use->def;
        const resolve::Def& td = r_->defs[trait];
        const std::string tname(names_->str(td.name));
        const std::string sname = t_->name(self);
        std::optional<std::string> wrong;
        if (td.kind != DefKind::Trait) {
            wrong = "`" + tname + "` is a " + std::string(resolve::kind_name(td.kind)) +
                    ", not a trait";
        } else if (td.decl == nullptr && tname == "Copy") {
            wrong =
                "`Copy` is not implemented: a type is Copy when all its parts are (keel-types(7) "
                "COPY AND MOVE)";
        } else if (td.decl == nullptr) {
            wrong = "`" + tname + "` comes with the collections that need it";
        } else if (!im.type_params.empty()) {
            wrong =
                "an impl of a trait is for a type that is not generic: generic impls come later";
        }
        const Type st = (*t_)[t_->base(self)];
        const bool adt = st.kind == TypeKind::Adt && adts_.contains(st.def);
        if (!wrong && (!adt || adts_[st.def].generics != 0) && st.kind != TypeKind::Int &&
            st.kind != TypeKind::Bool && st.kind != TypeKind::Str) {
            wrong = "an impl of a trait is for a struct, an enum, an integer type, `bool` or "
                    "`str`, not `" +
                    sname + "`";
        }
        if (!wrong && trait == alloc_trait() &&
            !(adt && r_->modules[r_->defs[st.def].module].starts_with("std."))) { // W5's
            wrong = "`Alloc` is implemented by std only: an allocator of your own needs trusted "
                    "code, which comes with W5 (keel-trusted(7))";
        }
        if (!wrong && trait == out_->drop_trait && !adt) { // keel-ownership(7) DROP
            wrong = "an impl of `Drop` is for a struct or an enum: `" + sname +
                    "` owns nothing to drop";
        }
        if (!wrong && !im.items.empty()) {
            const resolve::DefId first = r_->decl_of(im.items.front());
            const std::uint32_t here = first.valid() ? r_->defs[first].module : td.module;
            // `str`'s module is std.str, where its impls live (KEEL-128)
            const bool type_here =
                (adt && r_->defs[st.def].decl != nullptr && r_->defs[st.def].module == here) ||
                (st.kind == TypeKind::Str && r_->modules[here] == "std.str");
            if (td.module != here && !type_here) {
                wrong = "an impl of `" + tname + "` for `" + sname +
                        "` must be in the module of `" + tname + "` or of `" + sname + "`";
            }
        }
        if (!wrong && out_->impl_of(trait, self) != nullptr) {
            wrong = "`" + sname + "` already has an impl of `" + tname + "`";
        }
        if (wrong) {
            report(Code::T0001, im.type->span, *wrong);
            skip_members();
            return;
        }
        // A trait with errors of its own was never declared: its impls are not checked
        // against it (BUG-0080).
        const auto declared = out_->traits.find(trait);
        if (declared == out_->traits.end()) {
            skip_members();
            return;
        }
        TraitImpl ti{trait, t_->strip_refinements(self), &im, {}, in_std(im)};
        const ast::TraitItem& tr = *declared->second;
        for (const ast::Item* member : im.items) {
            impl_method(*member, tr, tname, self, ti);
        }
        for (const ast::Item* tm : tr.items) {
            if (tm->kind != ast::ItemKind::Fn) {
                continue;
            }
            const Symbol name = as<ast::FnItem>(*tm).name.name;
            const bool given = std::any_of(ti.methods.begin(), ti.methods.end(),
                                           [&](const auto& m) { return m.first == name; });
            if (!given) {
                std::string lacks = "`impl ";
                lacks += tname;
                lacks += " for ";
                lacks += sname;
                lacks += "` lacks `";
                lacks += names_->str(name);
                lacks += "`";
                report(Code::T0001, im.type->span, lacks,
                       std::string("give each of the trait's methods (keel-generics(7) TRAITS)"));
            }
        }
        out_->impls.push_back(std::move(ti));
    }

    // One method of `impl Trait for self`: the trait's, with the trait's signature for `self`.
    void impl_method(const ast::Item& member, const ast::TraitItem& tr, const std::string& tname,
                     TypeId self, TraitImpl& ti) {
        if (member.kind != ast::ItemKind::Fn) {
            report(Code::T0001, member.span, "an impl of a trait holds only its methods");
            return;
        }
        const auto& f = as<ast::FnItem>(member);
        fn_signature(f, self);
        const ast::FnItem* declared = nullptr;
        for (const ast::Item* tm : tr.items) {
            if (tm->kind == ast::ItemKind::Fn && as<ast::FnItem>(*tm).name.name == f.name.name) {
                declared = &as<ast::FnItem>(*tm);
            }
        }
        const std::string mname(names_->str(f.name.name));
        if (declared == nullptr) {
            report(Code::T0004, f.name.span, "`" + tname + "` has no method `" + mname + "`");
            return;
        }
        const resolve::DefId def = r_->decl_of(&f);
        const TypeId want = t_->substitute(def_type(r_->decl_of(declared)), {self});
        if (t_->strip_refinements(def_type(def)) != t_->strip_refinements(want)) {
            report(Code::T0001, f.name.span,
                   "`" + mname + "` is `" + t_->name(def_type(def)) + "` here, but `" + tname +
                       "` declares `" + t_->name(want) + "`");
            ti.methods.emplace_back(f.name.name, def); // given, if wrongly: not also "lacks"
            return;
        }
        for (const ast::Contract& c : f.contracts) {
            if (c.kind != ast::ContractKind::Decreases) {
                report(Code::T0001, c.span,
                       "an impl's method has its trait's contract: write it in the trait",
                       std::string("keel-generics(7) TRAITS"));
                break;
            }
        }
        ti.methods.emplace_back(f.name.name, def);
        trait_methods_.insert(def);
        if (ti.trait == out_->drop_trait) {
            drop_methods_.insert(def); // never called but by dropping (keel-ownership(7) DROP)
        }
        const resolve::DefId key = method_key(self).value_or(resolve::DefId{});
        if (!key.valid()) {
            return;
        }
        ast::SelfKind kind = ast::SelfKind::None;
        for (const ast::Param& p : f.params) {
            if (p.self_kind != ast::SelfKind::None) {
                kind = p.self_kind;
            }
        }
        std::vector<Method>& ms = methods_[key];
        if (std::any_of(ms.begin(), ms.end(),
                        [&](const Method& m) { return m.name == f.name.name; })) {
            report(Code::N0002, f.name.span,
                   "`" + mname + "` is already a method of `" + t_->name(self) + "`");
            return;
        }
        ms.push_back(Method{f.name.name, def, kind});
    }

    // keel-generics(7) CORE TRAITS: `impl Ord for X` needs `impl Eq for X`.
    void ord_needs_eq() {
        for (const TraitImpl& i : out_->impls) {
            if (i.trait == out_->ord_trait && out_->eq_trait.valid() &&
                out_->impl_of(out_->eq_trait, i.type) == nullptr) {
                report(Code::T0001, i.item->type->span,
                       "`impl Ord for " + t_->name(i.type) + "` needs `impl Eq for " +
                           t_->name(i.type) + "`",
                       std::string("Ord's law `consistent` ties `cmp` to `eq`"));
            }
        }
    }

    // Where a type's methods are kept: its struct's or enum's definition, or for an integer type
    // or `bool`, its built-in name's (their methods are std's trait impls).
    std::optional<resolve::DefId> method_key(TypeId t) {
        const Type& x = (*t_)[t_->base(t)];
        if (x.kind == TypeKind::Adt && adts_.contains(x.def)) {
            return x.def;
        }
        if (x.kind != TypeKind::Int && x.kind != TypeKind::Bool && x.kind != TypeKind::Str) {
            return std::nullopt;
        }
        const std::string n = t_->name(t_->base(t));
        if (builtin_defs_.empty()) {
            const std::span<const resolve::Def> defs = r_->defs.all();
            for (std::size_t i = 0; i < defs.size(); ++i) {
                if (defs[i].kind == DefKind::BuiltinType) {
                    builtin_defs_[std::string(names_->str(defs[i].name))] =
                        resolve::DefId(static_cast<resolve::DefId::Raw>(i));
                }
            }
        }
        const auto it = builtin_defs_.find(n);
        return it == builtin_defs_.end() ? std::nullopt : std::optional(it->second);
    }

    // ---- Pass 1: signatures, so a call can come before the function it calls

    void signature(const ast::Item& it) {
        if (it.kind == ast::ItemKind::Fn) {
            fn_signature(as<ast::FnItem>(it), t_->opaque());
        } else if (it.kind == ast::ItemKind::Const) {
            const auto& c = as<ast::ConstItem>(it);
            set_def(&it, c.type != nullptr ? lower(*c.type) : t_->unit()); // `const _`: ()
        } else if (it.kind == ast::ItemKind::Struct) {
            struct_signature(it);
        } else if (it.kind == ast::ItemKind::Enum) {
            enum_signature(it);
        } else if (it.kind == ast::ItemKind::Alias) {
            const resolve::DefId id = r_->decl_of(&it);
            const TypeId t =
                id.valid() ? alias_type(id, as<ast::AliasItem>(it).name.span) : t_->error();
            if (const auto self = self_of_.find(id); self != self_of_.end()) {
                out_->defs[self->second] = t_->base(t); // `self` in the `where` is the base
            }
        } else if (it.kind == ast::ItemKind::Impl) {
            impl_signatures(as<ast::ImplItem>(it));
        }
    }

    // keel-generics(7) BOUNDS (KEEL-095): every type argument written for a struct's or enum's
    // parameter meets its bounds. Checked once every struct's bounds are known, in the bounds of
    // the generic it was written in, and after the bodies' for the types written in them.
    void adt_bounds_met() {
        const std::vector<Bounds> saved = bounds_;
        for (const PendingBound& p : pending_bounds_) {
            const auto b = adt_bounds_.find(p.def);
            if (b == adt_bounds_.end() || p.param >= b->second.size() ||
                b->second[p.param].is_const) {
                continue;
            }
            bounds_ = p.context;
            if (const auto miss = unmet(p.arg, b->second[p.param])) {
                const std::vector<std::string>& ps = adt_param_names_[p.def];
                report(Code::T0001, p.span,
                       "`" + t_->name(p.arg) + "` is not `" + *miss + "`, which `" +
                           std::string(names_->str(r_->defs[p.def].name)) + "`'s `" +
                           (p.param < ps.size() ? ps[p.param] : std::string("?")) + "` needs",
                       std::string("keel-generics(7) BOUNDS"));
            }
        }
        pending_bounds_.clear();
        bounds_ = saved;
    }

    // A struct's or enum's type parameters (KEEL-027): `param(i)` in its fields and payloads.
    // Their bounds (KEEL-095) are in scope in its invariant, and every type written with it is
    // checked against them.
    TypeId adt_params(const ast::Item& it, std::span<const ast::Ident> ps,
                      std::span<const ast::TypeBound> bounds,
                      std::span<const ast::ConstParam> consts) {
        const resolve::DefId id = r_->decl_of(&it);
        adt_bounds_[id] = generic_params(ps, bounds, 0, consts);
        std::vector<std::string>& names = adt_param_names_[id];
        for (const ast::Ident& p : ps) {
            names.emplace_back(names_->str(p.name));
        }
        std::vector<TypeId> args;
        for (std::size_t i = 0; i < ps.size(); ++i) {
            args.push_back(t_->param(i, std::string(names_->str(ps[i].name))));
        }
        return adts_.contains(id) ? t_->adt(id, std::string(names_->str(adts_[id].name)), args)
                                  : t_->error();
    }

    void struct_signature(const ast::Item& it) {
        const resolve::DefId id = r_->decl_of(&it);
        const auto& st = as<ast::StructItem>(it);
        const TypeId self_type = adt_params(it, st.type_params, st.bounds, st.const_params);
        const std::vector<Bounds> saved = bounds_; // a field's types are checked in the struct's
        bounds_ = adt_bounds_[id];                 // own bounds (BUG-0078)
        for (const ast::Field& f : as<ast::StructItem>(it).fields) {
            const TypeId ft = lower(*f.type);
            set_def(&f, ft);
            if (const auto a = adts_.find(id); a != adts_.end()) {
                a->second.fields.push_back(
                    {f.name.name, r_->decl_of(&f), ft, f.is_pub, {}, f.type->span});
            }
        }
        bounds_ = saved;
        if (const auto self = self_of_.find(id); self != self_of_.end() && adts_.contains(id)) {
            out_->defs[self->second] = self_type;
        }
    }

    void enum_signature(const ast::Item& it) {
        const resolve::DefId id = r_->decl_of(&it);
        const auto& en = as<ast::EnumItem>(it);
        (void)adt_params(it, en.type_params, en.bounds, en.const_params);
        const std::vector<Bounds> saved = bounds_; // in the enum's own bounds (BUG-0078)
        bounds_ = adt_bounds_[id];
        for (const ast::Variant& v : as<ast::EnumItem>(it).variants) {
            hir::AdtVariant hv;
            hv.name = v.name.name;
            hv.def = r_->decl_of(&v);
            for (const ast::Type* p : v.payload) {
                hv.payload.push_back(lower(*p));
                hv.payload_spans.push_back(p->span);
            }
            if (const auto a = adts_.find(id); a != adts_.end()) {
                a->second.variants.push_back(std::move(hv));
            }
        }
        bounds_ = saved;
    }

    // A function's type; a method's `self` comes first, as a `self_type` value or reference.
    void fn_signature(const ast::FnItem& f, TypeId self_type, std::size_t outer = 0,
                      const std::vector<Bounds>& outer_bounds = {}) {
        std::vector<Bounds> all = outer_bounds;
        const std::vector<Bounds> own =
            generic_params(f.type_params, f.bounds, outer, f.const_params);
        all.insert(all.end(), own.begin(), own.end());
        if (const resolve::DefId d = r_->decl_of(&f); d.valid() && !all.empty()) {
            std::vector<std::vector<resolve::DefId>> traits;
            traits.reserve(all.size());
            for (const Bounds& b : all) {
                traits.push_back(b.traits);
            }
            out_->bounds[d] = std::move(traits); // lowering: std's impls an instance uses
            generics_[d] = Generic{std::move(all), outer, std::string(names_->str(f.name.name))};
        }
        bounds_ = generics_.contains(r_->decl_of(&f)) ? generics_[r_->decl_of(&f)].bounds
                                                      : std::vector<Bounds>{}; // KEEL-095
        std::vector<TypeId> params;
        for (const ast::Param& p : f.params) {
            TypeId pt = t_->opaque();
            if (p.self_kind == ast::SelfKind::None) {
                pt = lower(*p.type);
            } else if (!lenient(self_type)) {
                pt = p.self_kind == ast::SelfKind::Value
                         ? self_type
                         : t_->ref(self_type, p.self_kind == ast::SelfKind::RefMut);
            }
            set_def(&p, pt);
            params.push_back(pt);
        }
        set_def(&f, t_->fn(std::move(params), f.ret != nullptr ? lower(*f.ret) : t_->unit()));
        bounds_.clear();
    }

    // ---- Generic code (keel-generics(7)): std's only in W3 (KEEL-090)

    // One `T: Name` (keel-generics(7) BOUNDS): a trait, std.core's Eq and Ord included; `Copy`,
    // which is structural; the rest T0001.
    void bound(const ast::TypeBound& b, Bounds& to) {
        const resolve::Use* u = r_->use_of(&b);
        if (u == nullptr || !u->def.valid()) {
            return; // N0001 or N0002 was reported
        }
        const resolve::Def& d = r_->defs[u->def];
        const std::string n(names_->str(d.name));
        const bool core = d.decl == nullptr || r_->modules[d.module] == "std.core";
        if (d.kind != DefKind::Trait) {
            report(Code::T0001, b.name.span,
                   "`" + n + "` is a " + std::string(resolve::kind_name(d.kind)) +
                       ", not a trait: a bound is a trait",
                   std::string("keel-generics(7) BOUNDS"));
        } else if (core && n == "Copy") {
            to.copy = true;
        } else if (core && n == "Int") { // structural, as Copy: any machine integer type
            to.integer = to.copy = to.ord = to.eq = true;
            if (out_->eq_trait.valid() &&
                std::find(to.traits.begin(), to.traits.end(), out_->eq_trait) == to.traits.end()) {
                to.traits.push_back(out_->eq_trait);
            }
            if (out_->ord_trait.valid() &&
                std::find(to.traits.begin(), to.traits.end(), out_->ord_trait) == to.traits.end()) {
                to.traits.push_back(out_->ord_trait);
            }
            return;
        } else if (core && n == "Eq") {
            to.eq = true;
        } else if (core && n == "Ord") {
            to.ord = to.eq = true;
        } else if (d.decl == nullptr) {
            report(Code::T0001, b.name.span,
                   "`" + n + "` is not a bound yet: it comes with the collections that need it",
                   std::string("the bounds of std.core are `Eq`, `Ord` and `Copy`"));
            return;
        } else if (core && n == "Drop") {
            report(Code::T0001, b.name.span, "`Drop` is not a bound",
                   std::string("every type can be dropped; `Drop` gives a type something to do "
                               "then"));
            return;
        }
        if (d.kind == DefKind::Trait && d.decl != nullptr) {
            to.traits.push_back(u->def);
        }
        if (to.ord && out_->eq_trait.valid() &&
            std::find(to.traits.begin(), to.traits.end(), out_->eq_trait) == to.traits.end()) {
            to.traits.push_back(out_->eq_trait); // Ord's T is Eq too
        }
    }

    // Type parameter i of a generic is `param(outer + i)`: an impl's come first, then its
    // method's own, which is the order a call's instance arguments are in. Returns their bounds
    // (keel-generics(7) BOUNDS: `Eq`, `Ord` and `Copy`, built in until traits, KEEL-028).
    // A const parameter (`const N: usize`, KEEL-125) is a parameter too, at its place in the list;
    // its Bounds say it is one, and its type must be usize.
    std::vector<Bounds> generic_params(std::span<const ast::Ident> ps,
                                       std::span<const ast::TypeBound> bounds, std::size_t outer,
                                       std::span<const ast::ConstParam> consts = {}) {
        for (std::size_t i = 0; i < ps.size(); ++i) {
            const resolve::DefId d = r_->decl_of(&ps[i]);
            if (d.valid()) {
                type_params_[d] = t_->param(outer + i, std::string(names_->str(ps[i].name)));
            }
        }
        std::vector<Bounds> out(ps.size());
        const_slots_.resize(outer); // an impl's come first; a method's own follow
        const_slots_.resize(outer + ps.size(), false);
        for (const ast::ConstParam& c : consts) {
            if (c.index >= ps.size()) {
                continue;
            }
            out[c.index].is_const = true;
            const_slots_[outer + c.index] = true;
            const resolve::DefId d = r_->decl_of(&ps[c.index]);
            if (d.valid()) {
                out_->const_params[d] = type_params_[d];
            }
            const TypeId t = lower(*c.type);
            if (!lenient(t) && t != t_->integer(IntKind::Usize)) {
                report(Code::T0001, c.type->span,
                       "a const parameter is a `usize`, not a `" + t_->name(t) + "`",
                       std::string("it is a length (keel-generics(7) Const parameters)"));
            }
        }
        for (const ast::TypeBound& b : bounds) {
            if (b.param < out.size()) {
                bound(b, out[b.param]);
            }
        }
        return out;
    }
    // Is the item declaring this node in a std module?
    [[nodiscard]] bool item_in_std(const ast::Ident& p) const {
        const resolve::DefId d = r_->decl_of(&p);
        return d.valid() && r_->modules[r_->defs[d].module].starts_with("std.");
    }
    [[nodiscard]] bool in_std(const ast::ImplItem& im) const {
        if (!im.type_params.empty()) {
            return item_in_std(im.type_params.front());
        }
        for (const ast::Item* member : im.items) {
            if (const resolve::DefId d = r_->decl_of(member); d.valid()) {
                return r_->modules[r_->defs[d].module].starts_with("std.");
            }
        }
        return false;
    }

    // keel-functions(7) METHODS: an `impl` for a struct or enum of this module.
    void impl_signatures(const ast::ImplItem& im) {
        if (!im.trait_path.empty()) {
            trait_impl(im);
            return;
        }
        const std::vector<Bounds> impl_bounds =
            generic_params(im.type_params, im.bounds, 0, im.const_params);
        bounds_ = impl_bounds; // what its types may use (KEEL-095)
        const TypeId self = lower(*im.type);
        bounds_.clear();
        const Type st = (*t_)[self]; // a copy: fn_signature below interns, which may move the table
        const bool ours = st.kind == TypeKind::Adt && adts_.contains(st.def) &&
                          (r_->defs[st.def].decl != nullptr || in_std(im)); // std: the prelude's
        if (!ours && !lenient(self)) {
            report(Code::T0001, im.type->span,
                   "an `impl` block is for a struct or enum of this module, not `" +
                       t_->name(self) + "`");
        }
        for (const ast::Item* member : im.items) {
            if (member->kind != ast::ItemKind::Fn) {
                signature(*member);
                continue;
            }
            const auto& f = as<ast::FnItem>(*member);
            fn_signature(f, ours ? self : t_->opaque(), im.type_params.size(), impl_bounds);
            if (!ours) {
                continue;
            }
            const resolve::DefId def = r_->decl_of(member);
            ast::SelfKind kind = ast::SelfKind::None;
            for (const ast::Param& p : f.params) {
                if (p.self_kind != ast::SelfKind::None) {
                    kind = p.self_kind;
                }
            }
            const hir::Adt& a = adts_[st.def];
            std::vector<Method>& ms = methods_[st.def];
            const bool twice = std::any_of(ms.begin(), ms.end(),
                                           [&](const Method& m) { return m.name == f.name.name; });
            const bool field =
                std::any_of(a.fields.begin(), a.fields.end(),
                            [&](const hir::AdtField& x) { return x.name == f.name.name; });
            if (twice || field) {
                report(Code::N0002, f.name.span,
                       "`" + std::string(names_->str(f.name.name)) + "` is already " +
                           (field ? "a field" : "a method") + " of `" +
                           std::string(names_->str(a.name)) + "`");
                continue;
            }
            ms.push_back(Method{f.name.name, def, kind});
        }
    }

    // A struct or enum that holds itself by value has no size (keel-types(7)): T0001, once.
    void sized(const ast::Module& m) {
        for (const ast::Item* it : m.items) {
            if (it->kind != ast::ItemKind::Struct && it->kind != ast::ItemKind::Enum) {
                continue;
            }
            const resolve::DefId id = r_->decl_of(it);
            std::unordered_set<resolve::DefId> seen;
            if (id.valid() && adts_.contains(id) && !unsized_.contains(id) && holds(id, id, seen)) {
                const ast::Ident& name = it->kind == ast::ItemKind::Struct
                                             ? as<ast::StructItem>(*it).name
                                             : as<ast::EnumItem>(*it).name;
                report(Code::T0001, name.span,
                       "`" + std::string(names_->str(name.name)) +
                           "` contains itself, so it has no size",
                       "a pointer to it can be held from W4 (`Box`)");
                unsized_.insert(id);
            }
        }
    }
    // Does a value of `adt` hold one of `target` (by value: not behind a reference or slice)?
    bool holds(resolve::DefId adt, resolve::DefId target,
               std::unordered_set<resolve::DefId>& seen) {
        if (!seen.insert(adt).second) {
            return false;
        }
        const hir::Adt& a = adts_.at(adt);
        std::vector<TypeId> parts;
        parts.reserve(a.fields.size());
        for (const hir::AdtField& f : a.fields) {
            parts.push_back(f.type);
        }
        for (const hir::AdtVariant& v : a.variants) {
            parts.insert(parts.end(), v.payload.begin(), v.payload.end());
        }
        for (const TypeId part : parts) {
            const TypeId t = by_value(part);
            if ((*t_)[t].kind != TypeKind::Adt) {
                continue;
            }
            std::vector<TypeId> held = {t}; // Option<Self>: its payload holds Self too
            for (const TypeId arg : (*t_)[t].params) {
                held.push_back(by_value(arg));
            }
            if (std::any_of(held.begin(), held.end(),
                            [&](TypeId h) { return holds_adt(h, target, seen); })) {
                return true;
            }
        }
        return false;
    }
    bool holds_adt(TypeId h, resolve::DefId target, std::unordered_set<resolve::DefId>& seen) {
        const Type& y = (*t_)[h];
        return y.kind == TypeKind::Adt &&
               (y.def == target || (adts_.contains(y.def) && holds(y.def, target, seen)));
    }

    // What a value of `t` holds in place: through arrays and refinements, not references.
    [[nodiscard]] TypeId by_value(TypeId t) const {
        while ((*t_)[t].kind == TypeKind::Array || (*t_)[t].kind == TypeKind::Refined) {
            t = (*t_)[t].params[0];
        }
        return t;
    }

    void set_def(const void* decl, TypeId t) {
        const resolve::DefId id = r_->decl_of(decl);
        if (id.valid()) {
            out_->defs[id] = t;
        }
    }
    [[nodiscard]] TypeId def_type(resolve::DefId id) const {
        const auto it = out_->defs.find(id);
        return it == out_->defs.end() ? t_->opaque() : it->second;
    }

    // ---- Pass 2: bodies

    void body(const ast::Item& it) {
        if (const resolve::DefId d = r_->decl_of(&it); d.valid()) {
            item_ = d; // whose module's privacy rules apply (KEEL-025)
        }
        attributes(it);
        switch (it.kind) {
        case ast::ItemKind::Fn:
            fn(as<ast::FnItem>(it));
            return;
        case ast::ItemKind::Const: {
            const auto& c = as<ast::ConstItem>(it);
            if (c.is_assert) {
                static_assertion(c);
                return;
            }
            (void)check(*c.value, def_type(r_->decl_of(&it)));
            return;
        }
        case ast::ItemKind::Law: {
            const auto& l = as<ast::LawItem>(it);
            for (const ast::Param& p : l.params) {
                set_def(&p, p.type != nullptr ? lower(*p.type) : t_->opaque());
            }
            ret_ = t_->opaque();
            const Spec in_law(spec_, true);
            (void)check(*l.rule, t_->boolean());
            if (l.proof != nullptr) {
                (void)infer(*l.proof); // a ghost proof: still mathematical (in_law is on)
            }
            return;
        }
        case ast::ItemKind::Struct:
            if (const ast::Expr* inv = as<ast::StructItem>(it).invariant) {
                const Spec in_invariant(spec_, true);
                const auto b = adt_bounds_.find(r_->decl_of(&it)); // its parameters' (KEEL-095)
                bounds_ = b != adt_bounds_.end() ? b->second : std::vector<Bounds>{};
                (void)check(*inv, t_->boolean());
                bounds_.clear();
            }
            return;
        case ast::ItemKind::Alias: {
            const auto& al = as<ast::AliasItem>(it); // its type was lowered in pass 1
            if (al.where != nullptr) {
                const Spec in_where(spec_, true);
                (void)check(*al.where, t_->boolean());
            }
            return;
        }
        case ast::ItemKind::Impl: // its type was lowered in pass 1
            ++members_;
            for (const ast::Item* member : as<ast::ImplItem>(it).items) {
                body(*member);
            }
            --members_;
            return;
        case ast::ItemKind::Trait: // its methods' contracts and its laws, with `Self` bound by it
            ++members_;
            for (const ast::Item* member : as<ast::TraitItem>(it).items) {
                bounds_ = self_bounds(r_->decl_of(&it));
                body(*member);
            }
            --members_;
            bounds_.clear();
            return;
        case ast::ItemKind::Test:
            ret_ = t_->unit();
            (void)infer(*as<ast::TestItem>(it).body);
            return;
        case ast::ItemKind::Enum: // its payloads were lowered in pass 1
        case ast::ItemKind::Use:
        case ast::ItemKind::Error:
            return;
        }
    }

    void fn(const ast::FnItem& f) {
        const auto g = generics_.find(r_->decl_of(&f));
        bounds_ = g != generics_.end() ? g->second.bounds : std::vector<Bounds>{};
        const_slots_.clear();
        for (const Bounds& b : bounds_) {
            const_slots_.push_back(b.is_const);
        }
        const TypeId sig = def_type(r_->decl_of(&f));
        ret_ = (*t_)[sig].kind == TypeKind::Fn ? (*t_)[sig].ret : t_->opaque();
        const Spec in_body(spec_,
                           f.is_spec || f.is_lemma); // a spec fn's or lemma's body is spec too
        for (const ast::Contract& c : f.contracts) {
            const Spec in_contract(spec_, true);
            if (c.kind == ast::ContractKind::Decreases) {
                (void)integer(*c.expr, infer(*c.expr));
            } else {
                (void)check(*c.expr, t_->boolean());
            }
        }
        const auto place = out_->placements.find(&f);
        naked_ = place != out_->placements.end() && place->second.naked;
        if (f.body != nullptr && !f.is_extern) { // a trait's method is a signature (KEEL-028)
            trusted_ += f.is_trusted ? 1 : 0;    // keel-trusted(7): its body may use raw pointers
            (void)check(*f.body, ret_);
            trusted_ -= f.is_trusted ? 1 : 0;
        }
        trusted_fn(f);
        extern_fn(f);
        if (naked_) {
            naked_fn(f);
        }
        naked_ = false;
    }

    // keel-layout(7) @naked: a trusted fn returning (), whose body is operand-free asm only.
    void naked_fn(const ast::FnItem& f) {
        if (!f.is_trusted) {
            report(Code::T0001, f.name.span, "a `@naked` function is trusted code: it is only asm",
                   std::string("write `@naked` before `trusted fn`"));
            return;
        }
        if ((*t_)[ret_].kind != TypeKind::Unit) {
            report(Code::T0001, f.ret != nullptr ? f.ret->span : f.name.span,
                   "a `@naked` function returns `()`: its asm returns, the compiler does not",
                   std::string("leave the result in the ABI's register from the asm"));
        }
        const auto bare = [](const ast::Expr* e) {
            return e != nullptr && e->kind == ExprKind::Asm &&
                   as<ast::AsmExpr>(*e).operands.empty();
        };
        bool ok = f.body != nullptr && f.body->kind == ExprKind::Block;
        if (ok) {
            const auto& b = as<ast::BlockExpr>(*f.body);
            ok = b.tail == nullptr || bare(b.tail);
            for (const ast::Stmt* st : b.stmts) {
                ok = ok && st->kind == ast::StmtKind::Expr && bare(as<ast::ExprStmt>(*st).expr);
            }
        }
        if (!ok) {
            report(Code::T0001, f.body != nullptr ? f.body->span : f.name.span,
                   "a `@naked` function's body is asm with no operands, and nothing else",
                   std::string("there is no frame for anything else: no locals, no calls, no "
                               "operands (keel-layout(7) @naked)"));
        }
    }

    // ---- Linkage (keel-trusted(7) EXTERN C, keel-layout(7); KEEL-081)

    // What each attribute means (keel-layout(7)). The layout attributes were read before the
    // signatures (read_layout); here each is checked against the item it is on.
    void attributes(const ast::Item& it) {
        std::set<std::string, std::less<>> seen;
        for (const ast::Attr& a : it.attrs) {
            const std::string name(names_->str(a.name.name));
            static const std::set<std::string, std::less<>> known = {
                "export",  "repr",  "packed",        "align",
                "section", "naked", "panic_handler", "bitvector"};
            static const std::set<std::string, std::less<>> later = {"copy", "inline", "noinline",
                                                                     "may_diverge", "timeout"};
            if (known.contains(name) && !seen.insert(name).second) {
                report(Code::T0001, a.span, "`@" + name + "` is given twice",
                       std::string("an item takes each attribute once"));
            } else if (name == "export") {
                export_attr(it, a);
            } else if (known.contains(name)) {
                layout_attr(it, a, name);
            } else if (later.contains(name)) { // keel-layout(7) lists it; its ticket is to come
                report(Code::T0001, a.span, "`@" + name + "` is not available yet",
                       std::string("keel-layout(7) lists it, and a later ticket gives it its "
                                   "meaning"));
            } else {
                report(Code::T0001, a.span, "unknown attribute `@" + name + "`",
                       std::string("keel-layout(7) lists the attributes"));
            }
        }
        if (const auto l = layout_.find(r_->decl_of(&it)); l != layout_.end()) {
            repr_rules(it, l->second);
        }
    }

    // ---- Layout (keel-layout(7); KEEL-083)

    struct ItemLayout {
        bool repr_c = false;
        bool packed = false;
        std::uint32_t align = 0;
    };

    // `@repr(C)`, `@packed` and `@align(N)` on a struct or enum, read quietly before any type is
    // lowered, so a field's type can be judged C-layout whatever the order of the items.
    void read_layout(const ast::Item& it) {
        if (it.kind != ast::ItemKind::Struct && it.kind != ast::ItemKind::Enum) {
            return;
        }
        ItemLayout l;
        for (const ast::Attr& a : it.attrs) {
            const std::string_view name = names_->str(a.name.name);
            if (name == "repr" && repr_arg(a)) {
                l.repr_c = true;
            } else if (name == "packed") {
                l.packed = true;
            } else if (name == "align") {
                l.align = align_arg(a).value_or(0);
            }
        }
        if (l.repr_c || l.packed || l.align != 0) {
            layout_[r_->decl_of(&it)] = l;
        }
    }

    [[nodiscard]] bool repr_arg(const ast::Attr& a) const {
        return a.args.size() == 1 && a.args[0]->kind == ExprKind::Name &&
               names_->str(as<ast::NameExpr>(*a.args[0]).name) == "C";
    }

    // `@align(N)`'s N, if it is a power of two from 1 to 4096.
    [[nodiscard]] std::optional<std::uint32_t> align_arg(const ast::Attr& a) const {
        if (a.args.size() != 1 || a.args[0]->kind != ExprKind::Int) {
            return std::nullopt;
        }
        const Literal v = parse_int(names_->str(as<ast::LitExpr>(*a.args[0]).text));
        if (v.overflow || v.value == 0 || v.value > 4096 || (v.value & (v.value - 1)) != 0) {
            return std::nullopt;
        }
        return static_cast<std::uint32_t>(v.value);
    }

    // One layout attribute on `it`: what it applies to and its argument.
    void layout_attr(const ast::Item& it, const ast::Attr& a, const std::string& name) {
        const bool type = it.kind == ast::ItemKind::Struct || it.kind == ast::ItemKind::Enum;
        const bool fn = it.kind == ast::ItemKind::Fn;
        const bool cst = it.kind == ast::ItemKind::Const && !as<ast::ConstItem>(it).is_assert;
        const auto wrong = [&](const char* where) {
            report(Code::T0001, a.span, "`@" + name + "` goes on " + where,
                   std::string("keel-layout(7) ATTRIBUTES"));
        };
        if (name == "repr") {
            if (!type) {
                wrong("a struct or an enum");
            } else if (!repr_arg(a)) {
                report(Code::T0001, a.span, "`@repr` takes `C`", std::string("write `@repr(C)`"));
            }
        } else if (name == "packed") {
            if (it.kind != ast::ItemKind::Struct) {
                wrong("a struct");
            } else if (!a.args.empty()) {
                report(Code::T0001, a.span, "`@packed` takes no arguments",
                       std::string("write `@packed`"));
            }
        } else if (name == "align") {
            if (it.kind != ast::ItemKind::Struct && !cst) {
                wrong("a struct or a const");
            } else if (!align_arg(a)) {
                report(Code::T0001, a.span, "`@align` takes a power of two from 1 to 4096",
                       std::string("write `@align(16)`"));
            } else if (cst) {
                placement_const(it, a, "");
            }
        } else if (name == "section") {
            section_attr(it, a, fn, cst);
        } else if (name == "naked") {
            if (!fn) {
                wrong("a trusted fn");
            } else {
                out_->placements[&it].naked = true;
            }
        } else if (name == "panic_handler") {
            panic_handler_attr(it, a, fn);
        } else if (name == "bitvector") {
            bitvector_attr(it, a, fn);
        }
    }

    // keel-proving(7) BIT-VECTOR PROOFS: `@bitvector` on a fn or lemma, not a spec fn, with no
    // arguments; its parameters and result integers or bool.
    void bitvector_attr(const ast::Item& it, const ast::Attr& a, bool fn) {
        if (!fn || as<ast::FnItem>(it).is_extern ||
            (as<ast::FnItem>(it).is_spec && !as<ast::FnItem>(it).is_lemma)) {
            report(Code::T0001, a.span, "`@bitvector` goes on a function or a lemma",
                   std::string("a spec fn is expanded where a @bitvector function uses it "
                               "(keel-proving(7) BIT-VECTOR PROOFS)"));
            return;
        }
        if (!a.args.empty()) {
            report(Code::T0001, a.span, "`@bitvector` takes no arguments",
                   std::string("keel-proving(7) BIT-VECTOR PROOFS"));
            return;
        }
        const auto& f = as<ast::FnItem>(it);
        const hir::Type& s = (*t_)[def_type(r_->decl_of(&f))];
        if (s.kind != TypeKind::Fn) {
            return;
        }
        const auto scalar = [&](TypeId t) {
            const TypeKind k = (*t_)[t_->strip_refinements(t)].kind;
            return k == TypeKind::Int || k == TypeKind::Bool || k == TypeKind::Unit ||
                   k == TypeKind::Error;
        };
        for (std::size_t i = 0; i < s.params.size() && i < f.params.size(); ++i) {
            if (!scalar(s.params[i]) || (*t_)[s.params[i]].kind == TypeKind::Unit) {
                report(Code::T0001, f.params[i].span,
                       "a `@bitvector` function's parameter is an integer or a bool, not a `" +
                           t_->name(s.params[i]) + "`",
                       std::string("bit-vectors hold fixed-width integers (keel-proving(7) "
                                   "BIT-VECTOR PROOFS)"));
            }
        }
        if (!scalar(s.ret)) {
            report(Code::T0001, f.name.span,
                   "a `@bitvector` function returns an integer, a bool or `()`, not a `" +
                       t_->name(s.ret) + "`",
                   std::string("bit-vectors hold fixed-width integers (keel-proving(7) "
                               "BIT-VECTOR PROOFS)"));
        }
        out_->placements[&it].bitvector = true;
    }

    // keel-layout(7) @panic_handler: an exec fn(msg: str, at: str) -> (), not generic and not a
    // method, one in the program.
    void panic_handler_attr(const ast::Item& it, const ast::Attr& a, bool fn) {
        if (!fn || members_ > 0) {
            report(Code::T0001, a.span,
                   fn ? "`@panic_handler` goes on a function, not a method"
                      : "`@panic_handler` goes on a function",
                   std::string("keel-layout(7) @panic_handler"));
            return;
        }
        if (!a.args.empty()) {
            report(Code::T0001, a.span, "`@panic_handler` takes no arguments",
                   std::string("write `@panic_handler` alone (keel-layout(7) @panic_handler)"));
            return;
        }
        const auto& f = as<ast::FnItem>(it);
        const TypeId sig = def_type(r_->decl_of(&f));
        const hir::Type& s = (*t_)[sig];
        const auto is_str = [&](TypeId t) { return (*t_)[t].kind == TypeKind::Str; };
        const bool shape = s.kind == TypeKind::Fn && s.params.size() == 2 && is_str(s.params[0]) &&
                           is_str(s.params[1]) && (*t_)[s.ret].kind == TypeKind::Unit;
        if (f.is_spec || f.is_lemma || f.is_extern || !f.type_params.empty() || !shape) {
            report(Code::T0001, f.name.span,
                   "a `@panic_handler` is `fn " + std::string(names_->str(f.name.name)) +
                       "(msg: str, at: str)`, returning `()`",
                   std::string("an exec function of a panic's message and source position, not "
                               "generic (keel-layout(7) @panic_handler)"));
            return;
        }
        if (panic_handler_.has_value()) {
            report(Code::T0001, a.span, "a second `@panic_handler`",
                   std::string("a program has one: keep the other, or merge them"));
            return;
        }
        panic_handler_ = a.span;
        out_->placements[&it].panic_handler = true;
    }

    void section_attr(const ast::Item& it, const ast::Attr& a, bool fn, bool cst) {
        if (!fn && !cst) {
            report(Code::T0001, a.span, "`@section` goes on a fn or a const",
                   std::string("keel-layout(7) ATTRIBUTES"));
            return;
        }
        std::string sec;
        if (a.args.size() == 1 && a.args[0]->kind == ExprKind::Str) {
            sec = hir::string_bytes(names_->str(as<ast::LitExpr>(*a.args[0]).text));
        }
        const bool ok =
            sec.size() > 1 && sec[0] == '.' && std::all_of(sec.begin(), sec.end(), [](char c) {
                return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '_' ||
                       c == '$';
            });
        if (!ok) {
            report(Code::T0001, a.span, "`@section` takes a section name such as `\".text.boot\"`",
                   std::string("a `.`, then letters, digits, `.`, `_` and `$`"));
            return;
        }
        if (cst) {
            placement_const(it, a, sec);
        } else {
            out_->placements[&it].section = sec;
        }
    }

    // A const placed in memory: its type needs a C layout.
    void placement_const(const ast::Item& it, const ast::Attr& a, const std::string& sec) {
        const TypeId t = def_type(r_->decl_of(&it));
        if (!lenient(t) && !c_layout(t)) {
            report(Code::T0001, a.span,
                   "a const placed in memory needs a C-layout type, and this is a `" + t_->name(t) +
                       "`",
                   std::string("integers, `bool`, raw pointers, arrays of them, and @repr(C) "
                               "types (keel-layout(7))"));
            return;
        }
        Typing::Placement& p = out_->placements[&it];
        if (!sec.empty()) {
            p.section = sec;
        } else {
            p.align = align_arg(a).value_or(0);
        }
    }

    // keel-layout(7) @repr(C) and @packed: each field C-layout; no generics; not empty; an enum
    // without payloads; @packed and @align only with @repr(C), and not together.
    void repr_rules(const ast::Item& it, const ItemLayout& l) {
        const Span at = it.span;
        if ((l.packed || l.align != 0) && !l.repr_c && it.kind == ast::ItemKind::Struct &&
            l.packed) {
            report(Code::T0001, at, "a `@packed` struct needs `@repr(C)`",
                   std::string("packing is a C layout: add `@repr(C)`"));
        }
        if (l.packed && l.align != 0) {
            report(Code::T0001, at, "a struct cannot be both `@packed` and `@align`",
                   std::string("choose one: packing gives alignment 1"));
        }
        if (!l.repr_c) {
            return;
        }
        const resolve::DefId d = r_->decl_of(&it);
        const auto a = adts_.find(d);
        if (a == adts_.end()) {
            return;
        }
        if (a->second.generics > 0) {
            report(Code::T0001, at, "a `@repr(C)` type cannot be generic",
                   std::string("C has no generics: write one struct for each type"));
            return;
        }
        if (a->second.is_enum) {
            repr_enum(it, a->second);
            return;
        }
        if (a->second.fields.empty()) {
            report(Code::T0001, at, "a `@repr(C)` struct needs a field",
                   std::string("C has no empty structs"));
        }
        const auto& fields = as<ast::StructItem>(it).fields;
        for (std::size_t i = 0; i < a->second.fields.size() && i < fields.size(); ++i) {
            const TypeId ft = a->second.fields[i].type;
            if (l.packed && aligned_inside(ft)) {
                report(Code::T0001, fields[i].type != nullptr ? fields[i].type->span : at,
                       "a `@packed` struct cannot hold a `" + t_->name(ft) +
                           "`, which has an `@align` type in it",
                       std::string("packing would break that alignment: drop one of them"));
                continue;
            }
            if (!lenient(ft) && !c_layout(ft)) {
                report(Code::T0001, fields[i].type != nullptr ? fields[i].type->span : at,
                       "a `@repr(C)` struct's field is a `" + t_->name(ft) +
                           "`, which has no C layout",
                       std::string("integers, `bool`, raw pointers, arrays of them, and "
                                   "@repr(C) types (keel-layout(7))"));
            }
        }
    }

    void repr_enum(const ast::Item& it, const hir::Adt& a) {
        if (a.variants.empty()) {
            report(Code::T0001, it.span, "a `@repr(C)` enum needs a variant",
                   std::string("C has no empty enums"));
        }
        for (const hir::AdtVariant& v : a.variants) {
            if (!v.payload.empty()) {
                report(Code::T0001, it.span,
                       "a `@repr(C)` enum has no payloads, and `" +
                           std::string(names_->str(v.name)) + "` has one",
                       std::string("a C enum is a number: keep the payload in a @repr(C) struct "
                                   "beside it"));
                return;
            }
        }
    }

    // keel-layout(7): integers, bool, raw pointers, arrays of these, and @repr(C) types.
    // NOLINTNEXTLINE(misc-no-recursion)
    // Does t mention a type parameter? Then each generic instance has its own answer.
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool has_param(TypeId t) const {
        const hir::Type& x = (*t_)[t];
        if (x.kind == TypeKind::Param) {
            return true;
        }
        return std::ranges::any_of(x.params, [&](TypeId p) { return has_param(p); });
    }

    [[nodiscard]] bool c_layout(TypeId t) const {
        const hir::Type& x = (*t_)[t];
        if (x.kind == TypeKind::Int || x.kind == TypeKind::Bool || x.kind == TypeKind::Ptr ||
            x.kind == TypeKind::Error || x.kind == TypeKind::Opaque) {
            return true;
        }
        if (x.kind == TypeKind::Array) {
            return x.len > 0 && c_layout(x.params[0]);
        }
        if (x.kind == TypeKind::Adt) {
            if (const auto a = adts_.find(x.def);
                a != adts_.end() && a->second.builtin == hir::Builtin::Reg) {
                return x.params.size() == 1 && register_width(x.params[0]); // std.mmio(3)
            }
            const auto l = layout_.find(x.def);
            return x.params.empty() && l != layout_.end() && l->second.repr_c;
        }
        return false;
    }

    // Does t have an @align(N) type in it: itself, an array element, or a field, all the way down?
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool aligned_inside(TypeId t) const {
        const hir::Type& x = (*t_)[t];
        if (x.kind == TypeKind::Array) {
            return aligned_inside(x.params[0]);
        }
        if (x.kind != TypeKind::Adt) {
            return false;
        }
        if (const auto l = layout_.find(x.def); l != layout_.end() && l->second.align > 1) {
            return true;
        }
        const auto a = adts_.find(x.def);
        if (a == adts_.end() || a->second.is_enum) {
            return false;
        }
        return std::any_of(a->second.fields.begin(), a->second.fields.end(),
                           [&](const hir::AdtField& f) { return aligned_inside(f.type); });
    }

    // Is `e` a field of a @packed struct (through parens)? Its address may be unaligned.
    [[nodiscard]] bool packed_field(const ast::Expr& e) const {
        if (e.kind == ExprKind::Paren) {
            return packed_field(*as<ast::ParenExpr>(e).inner);
        }
        if (e.kind != ExprKind::Field) {
            return false;
        }
        const auto base = out_->exprs.find(as<ast::FieldExpr>(e).base);
        if (base == out_->exprs.end()) {
            return false;
        }
        TypeId b = base->second;
        while ((*t_)[b].kind == TypeKind::Ref) {
            b = (*t_)[b].params[0];
        }
        if ((*t_)[b].kind != TypeKind::Adt) {
            return false;
        }
        const auto l = layout_.find((*t_)[b].def);
        return l != layout_.end() && l->second.packed;
    }

    // `size_of::<T>()` and `align_of::<T>()`: a C-layout type's, as a usize constant.
    std::optional<TypeId> layout_query(const ast::CallExpr& c) {
        const resolve::Use* use = r_->use_of(c.callee);
        if (use == nullptr || !use->def.valid() || r_->defs[use->def].kind != DefKind::BuiltinFn) {
            return std::nullopt;
        }
        const std::string name(names_->str(r_->defs[use->def].name));
        if (name != "size_of" && name != "align_of") {
            return std::nullopt;
        }
        record(*c.callee, t_->opaque());
        for (const ast::Expr* x : c.args) {
            (void)infer(*x);
        }
        if (c.type_args.size() != 1 || !c.args.empty()) {
            report(Code::T0002, c.span,
                   "`" + name + "` takes one type and no arguments: `" + name + "::<T>()`");
            return t_->integer(IntKind::Usize);
        }
        const TypeId t = lower(*c.type_args[0]);
        if (!lenient(t) && !has_param(t) && !c_layout(t)) { // a parameter's instances: lowering
            report(Code::T0001, c.type_args[0]->span,
                   "`" + name + "` of a `" + t_->name(t) + "`, which has no C layout",
                   std::string("Keel's own layout of it is not a promise; ask of integers, "
                               "`bool`, raw pointers, arrays of them, and @repr(C) types"));
        } else {
            out_->layout_queries[&c] = Typing::LayoutQuery{.type = t, .align = name == "align_of"};
        }
        return t_->integer(IntKind::Usize);
    }

    // `const _ = assert(cond)`: a bool, computed when compiling (the value is checked after
    // lowering, where sizes are known: lower.cpp).
    void static_assertion(const ast::ConstItem& c) {
        if (c.type != nullptr && (*t_)[lower(*c.type)].kind != TypeKind::Unit) {
            report(Code::T0001, c.type->span, "a `const _` holds an assertion, so its type is `()`",
                   std::string("write `const _ = assert(cond)`"));
        }
        (void)check(*c.value, t_->boolean());
    }

    // Why `@export` cannot go on `it`, if it cannot.
    [[nodiscard]] const char* unexportable(const ast::Item& it) const {
        if (it.kind != ast::ItemKind::Fn) {
            return "`@export` goes on a function";
        }
        const auto& f = as<ast::FnItem>(it);
        if (f.is_extern) {
            return "an extern is C's already: `@export` goes on a function written in Keel";
        }
        if (f.is_spec || f.is_lemma) {
            return "a spec fn or lemma has no code to call: only an exec function can be exported";
        }
        if (members_ > 0) {
            return "a method cannot be exported: export a function that calls it";
        }
        if (!f.type_params.empty()) {
            return "a generic function cannot be exported: export a function that calls one "
                   "instance";
        }
        return nullptr;
    }

    void export_attr(const ast::Item& it, const ast::Attr& a) {
        if (const char* why = unexportable(it)) {
            report(Code::T0001, a.span, why, std::string("keel-trusted(7) EXTERN C"));
            return;
        }
        const auto& f = as<ast::FnItem>(it);
        if (a.args.size() != 1 || a.args[0]->kind != ast::ExprKind::Str) {
            report(Code::T0001, a.span, "`@export` takes the C symbol's name",
                   std::string("write `@export(\"name\")`"));
            return;
        }
        std::string sym(names_->str(as<ast::LitExpr>(*a.args[0]).text));
        sym = sym.size() >= 2 ? sym.substr(1, sym.size() - 2) : std::string(); // the quotes
        const Span at = a.args[0]->span;
        if (const char* why = bad_symbol(sym)) {
            report(Code::T0001, at, "`" + sym + "` cannot be an exported name: " + why,
                   std::string("a C identifier that does not start with `_` or `keel_` "
                               "(keel-trusted(7) EXTERN C)"));
            return;
        }
        if (const auto [it2, fresh] = exports_.emplace(sym, at); !fresh) {
            (void)it2;
            report(Code::T0001, at, "`" + sym + "` is exported twice",
                   std::string("each exported name is one C symbol: rename one of them"));
            return;
        }
        abi_signature(f, "an exported function");
        out_->exports[&f] = sym;
    }

    // Why `sym` cannot be a C symbol Keel defines, if it cannot.
    [[nodiscard]] static const char* bad_symbol(const std::string& sym) {
        static const std::set<std::string, std::less<>> keywords = {
            "auto",    "break",  "case",     "char",     "const",    "continue", "default",
            "do",      "double", "else",     "enum",     "extern",   "float",    "for",
            "goto",    "if",     "inline",   "int",      "long",     "register", "restrict",
            "return",  "short",  "signed",   "sizeof",   "static",   "struct",   "switch",
            "typedef", "union",  "unsigned", "void",     "volatile", "while",    "bool",
            "true",    "false",  "_Bool",    "_Noreturn"};
        const bool identifier =
            !sym.empty() && std::isdigit(static_cast<unsigned char>(sym[0])) == 0 &&
            std::all_of(sym.begin(), sym.end(), [](char c) {
                return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
            });
        if (!identifier) {
            return "it is not a C identifier";
        }
        if (keywords.contains(sym)) {
            return "it is a C keyword";
        }
        if (sym == "main") {
            return "a hosted program's `main` is the runtime's";
        }
        if (sym.starts_with("_") || sym.starts_with("keel_")) {
            return "names starting with `_` are C's and with `keel_` Keel's own";
        }
        return nullptr;
    }

    void extern_fn(const ast::FnItem& f) {
        if (!f.is_extern) {
            return;
        }
        if (f.abi.valid() && names_->str(f.abi) != "\"C\"") {
            report(Code::T0001, f.abi_span, "unknown ABI " + std::string(names_->str(f.abi)),
                   std::string("Keel speaks only the C ABI: `extern \"C\"` (keel-trusted(7))"));
        }
        if (f.body != nullptr) {
            report(Code::T0001, f.body->span, "an extern has no body: its body is C",
                   std::string("remove the body, or make it a `trusted fn`"));
        }
        if (members_ > 0) {
            report(Code::T0001, f.name.span, "an extern goes at a module's top level",
                   std::string("declare it outside the impl, and call it from the method"));
        }
        if (!f.type_params.empty()) {
            report(Code::T0001, f.name.span, "an extern cannot be generic",
                   std::string("C has no generics: declare one extern for each type"));
        }
        for (const ast::Contract& c : f.contracts) {
            if (c.kind == ast::ContractKind::Decreases) {
                report(Code::T0001, c.span, "an extern has no `decreases`: what it runs is C's",
                       std::string("remove it; an extern's termination is its contract's "
                                   "promise"));
            }
        }
        abi_signature(f, "an extern");
    }

    // ---- Inline assembly (keel-trusted(7) INLINE ASSEMBLY; KEEL-082)

    TypeId asm_expr(const ast::AsmExpr& a) {
        trusted_only(a.span, "`asm`");
        std::size_t values = 0;
        std::map<std::string, Span, std::less<>> regs; // each named register, where it was named
        for (const ast::AsmOperand& op : a.operands) {
            if (op.value == nullptr && op.dir != ast::AsmDir::Clobber) {
                continue; // a syntax error was reported
            }
            if (op.dir != ast::AsmDir::Clobber) {
                ++values;
                asm_value(op);
            }
            if (!op.reg.valid()) {
                continue;
            }
            const std::string reg = hir::string_bytes(names_->str(op.reg));
            if (!asm_name(reg)) {
                report(Code::T0001, op.reg_span,
                       "`" + reg + "` is not a register" +
                           (op.dir == ast::AsmDir::Clobber ? " or `memory`" : ""),
                       std::string(R"(a register is named by an identifier: `"al"`, `"a0"`)"));
                continue;
            }
            if (op.dir == ast::AsmDir::Clobber && (reg == "memory" || reg == "cc")) {
                continue;
            }
            if (const auto [it, fresh] = regs.emplace(reg, op.reg_span); !fresh) {
                (void)it;
                report(Code::T0001, op.reg_span,
                       "the register `" + reg + "` is named twice in this asm",
                       std::string(op.dir == ast::AsmDir::Clobber
                                       ? "an operand's register cannot also be clobbered: the "
                                         "compiler already knows it changes"
                                       : "use `inout` for a register read and written"));
            }
        }
        asm_template(a, values);
        return t_->unit();
    }

    void asm_template(const ast::AsmExpr& a, std::size_t values) {
        if (!a.tmpl.valid() || naked_) { // a naked fn's asm is the assembler's as written
            return;
        }
        std::vector<hir::AsmPiece> pieces;
        if (const auto why =
                hir::split_asm(hir::string_bytes(names_->str(a.tmpl)), values, pieces)) {
            report(Code::T0001, a.tmpl_span, "this asm template is malformed: " + *why,
                   std::string("keel-trusted(7) INLINE ASSEMBLY: The template"));
        }
    }

    // An in operand's value, or an out or inout operand's place: of a C ABI type.
    void asm_value(const ast::AsmOperand& op) {
        if (op.dir != ast::AsmDir::In && !is_place(*op.value)) {
            (void)infer(*op.value);
            report(Code::T0006, op.value->span,
                   std::string("an asm's `") + (op.dir == ast::AsmDir::Out ? "out" : "inout") +
                       "` writes a place, and this is a value",
                   std::string("name a `var`, a field or element of one, or `*p` of a `*mut`"));
            return;
        }
        const TypeId t = op.dir == ast::AsmDir::In ? infer(*op.value) : place_type(*op.value);
        const TypeKind k = (*t_)[t].kind;
        const bool scalar = k == TypeKind::Int || k == TypeKind::Bool || k == TypeKind::Ptr;
        if (!lenient(t) && !scalar) {
            report(Code::T0001, op.value->span,
                   "an asm operand is a `" + t_->name(t) + "`, which a register cannot hold",
                   std::string("an operand is an integer, a `bool` or a raw pointer "
                               "(keel-trusted(7) INLINE ASSEMBLY)"));
        }
    }

    // A name, a field or element of a place, or `*e`: what may be written (keel-types(7)).
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] static bool is_place(const ast::Expr& e) {
        if (e.kind == ExprKind::Paren) {
            return is_place(*as<ast::ParenExpr>(e).inner);
        }
        if (e.kind == ExprKind::Field) {
            return is_place(*as<ast::FieldExpr>(e).base);
        }
        if (e.kind == ExprKind::Index) {
            return is_place(*as<ast::IndexExpr>(e).base);
        }
        if (e.kind == ExprKind::Unary) {
            return as<ast::UnaryExpr>(e).op == ast::UnOp::Deref;
        }
        return e.kind == ExprKind::Name;
    }

    [[nodiscard]] static bool asm_name(const std::string& r) {
        return !r.empty() && std::isdigit(static_cast<unsigned char>(r[0])) == 0 &&
               std::all_of(r.begin(), r.end(), [](char c) {
                   return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
               });
    }

    // keel-trusted(7) THE C ABI: integers, bool, raw pointers to those, and `()` as a result.
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool abi_type(TypeId t, bool result) const {
        const hir::Type& x = (*t_)[t];
        switch (x.kind) {
        case TypeKind::Int:
        case TypeKind::Bool:
        case TypeKind::Error:
        case TypeKind::Opaque: // an error already said
            return true;
        case TypeKind::Unit:
            return result;
        case TypeKind::Ptr:
            return abi_type(x.params[0], false);
        case TypeKind::Adt: // a @repr(C) struct or enum (keel-layout(7), KEEL-083)
            return c_layout(t);
        case TypeKind::Never:
        case TypeKind::Str:
        case TypeKind::MathInt:
        case TypeKind::Fn:
        case TypeKind::Array:
        case TypeKind::Slice:
        case TypeKind::Ref:
        case TypeKind::Range:
        case TypeKind::Refined: // its `where` would go unchecked on C's side
        case TypeKind::Param:
        case TypeKind::Seq:
        case TypeKind::Set:
        case TypeKind::Map:
        case TypeKind::Const:
            return false;
        }
        return false;
    }

    void abi_signature(const ast::FnItem& f, const std::string& what) {
        const TypeId sig = def_type(r_->decl_of(&f));
        if ((*t_)[sig].kind != TypeKind::Fn) {
            return;
        }
        const char* help = "pass a raw pointer (`*T`): C's types here are integers, `bool`, "
                           "@repr(C) types and raw pointers to those (keel-trusted(7) THE C ABI)";
        const std::vector<TypeId>& ps = (*t_)[sig].params;
        for (std::size_t i = 0; i < f.params.size() && i < ps.size(); ++i) {
            const ast::Param& p = f.params[i];
            if (p.self_kind != ast::SelfKind::None) {
                continue; // a method: reported as one
            }
            if (!abi_type(ps[i], false)) {
                report(Code::T0001, p.type != nullptr ? p.type->span : p.span,
                       what + "'s parameter `" + std::string(names_->str(p.name.name)) +
                           "` is a `" + t_->name(ps[i]) + "`, which C cannot take",
                       std::string(help));
            }
        }
        const TypeId ret = (*t_)[sig].ret;
        if (!abi_type(ret, true)) {
            report(Code::T0001, f.ret != nullptr ? f.ret->span : f.name.span,
                   what + " returns a `" + t_->name(ret) + "`, which C cannot take",
                   std::string(help));
        }
    }

    // keel-trusted(7): a `trusted fn` has a body, not verified, and its contract is assumed;
    // std's may have none, for the compiler to write (std.vec(3), KEEL-074).
    void trusted_fn(const ast::FnItem& f) {
        if (!f.is_trusted) {
            return;
        }
        const resolve::DefId id = r_->decl_of(&f);
        const bool std = id.valid() && r_->modules[r_->defs[id].module].starts_with("std.");
        if (!std && f.body == nullptr) { // only the compiler writes a body for a trusted fn
            report(Code::T0001, f.name.span, "a `trusted fn` needs a body",
                   std::string("only std's trusted functions are written by the compiler "
                               "(keel-trusted(7))"));
        }
    }

    // ---- Trusted code (keel-trusted(7), KEEL-080)

    // T0011 unless inside a trusted fn or block.
    void trusted_only(Span at, const std::string& what) {
        if (trusted_ == 0) {
            report(Code::T0011, at, what + " is trusted code's",
                   std::string("put it in a `trusted fn` with a contract, or a `trusted { ... }` "
                               "block that says what it learned with `assume`"));
        }
    }
    [[nodiscard]] bool is_ptr(TypeId t) const { return (*t_)[t].kind == TypeKind::Ptr; }

    // ---- Reporting and compatibility

    void report(Code code, Span span, std::string message, std::optional<std::string> help = {}) {
        Diagnostic d(code, span, std::move(message));
        if (help) {
            d.with_help(*help);
        }
        diags_->report(std::move(d));
    }

    [[nodiscard]] bool lenient(TypeId t) const {
        const TypeKind k = (*t_)[t].kind;
        return k == TypeKind::Error || k == TypeKind::Opaque;
    }
    [[nodiscard]] bool compatible(TypeId expected, TypeId found) {
        // A refinement is its base type here; the prover checks the predicate (keel-types(7)).
        expected = t_->strip_refinements(expected);
        found = t_->strip_refinements(found);
        return expected == found || lenient(expected) || lenient(found) ||
               (*t_)[found].kind == TypeKind::Never ||
               (spec_ && is_integer(expected) && is_integer(found)) || // mathematical integers
               coerces(expected, found) || (spec_ && borrows(expected, found)) ||
               (spec_ && same_collection(expected, found));
    }

    // In specs `seq<u8>` is a `seq<int>`: integers are mathematical there (KEEL-096).
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool same_collection(TypeId expected, TypeId found) {
        const Type e = (*t_)[expected]; // copies: compatible() may intern
        const Type f = (*t_)[found];
        const bool collection =
            e.kind == TypeKind::Seq || e.kind == TypeKind::Set || e.kind == TypeKind::Map;
        if (!collection || e.kind != f.kind || e.params.size() != f.params.size()) {
            return false;
        }
        for (std::size_t i = 0; i < e.params.size(); ++i) {
            if (!compatible(e.params[i], f.params[i])) {
                return false;
            }
        }
        return true;
    }

    // In specs a value is read where a `&` of it is wanted (`sorted(a[0..n])` for `&[u32]`):
    // references are read through there, so the borrow is implicit (keel-spec(7), KEEL-041).
    [[nodiscard]] bool borrows(TypeId expected, TypeId found) const { // refinements stripped
        const Type& e = (*t_)[expected];
        if (e.kind != TypeKind::Ref || e.is_mut || (*t_)[found].kind == TypeKind::Ref) {
            return false;
        }
        const TypeId to = e.params[0];
        return to == found ||
               ((*t_)[to].kind == TypeKind::Slice && (*t_)[found].kind == TypeKind::Array &&
                (*t_)[to].params[0] == (*t_)[found].params[0]);
    }

    // &[T; n] where &[T] is wanted, and &mut T where &T is (keel-types(7)).
    [[nodiscard]] bool coerces(TypeId expected, TypeId found) const { // refinements stripped
        const Type& e = (*t_)[expected];
        const Type& f = (*t_)[found];
        if (e.kind != TypeKind::Ref || f.kind != TypeKind::Ref || (e.is_mut && !f.is_mut)) {
            return false;
        }
        const TypeId to = e.params[0];
        const TypeId from = f.params[0];
        if (to == from) {
            return true; // &mut T as &T
        }
        return (*t_)[to].kind == TypeKind::Slice && (*t_)[from].kind == TypeKind::Array &&
               (*t_)[to].params[0] == (*t_)[from].params[0];
    }
    [[nodiscard]] bool is_integer(TypeId t) const {
        const TypeKind k = (*t_)[t].kind;
        return k == TypeKind::Int || k == TypeKind::MathInt || lenient(t) || int_param(t);
    }
    // A `T: Int` of the generic being checked: an integer of a width each instance decides.
    [[nodiscard]] bool int_param(TypeId t) const {
        const Type& x = (*t_)[t];
        return x.kind == TypeKind::Param && x.len < bounds_.size() && bounds_[x.len].integer;
    }

    // `found` where `expected` is wanted: T0001 unless compatible. Returns the type to go on with.
    TypeId expect(TypeId expected, TypeId found, Span span) {
        if (compatible(expected, found)) {
            if (spec_ && expected != found && is_integer(expected) && is_integer(found) &&
                !lenient(expected) && !lenient(found)) {
                return t_->math(false); // two integer types meet in a spec: both are `int`
            }
            return lenient(expected) ? found : expected;
        }
        report(Code::T0001, span,
               "expected `" + t_->name(expected) + "`, found `" + t_->name(found) + "`");
        return t_->error();
    }

    // An operand that must be an integer.
    TypeId integer(const ast::Expr& e, TypeId found) {
        if (is_integer(found)) {
            return found;
        }
        report(Code::T0001, e.span, "expected an integer, found `" + t_->name(found) + "`");
        return t_->error();
    }

    // A value's type is never a refinement: that is its declaration's (keel-types(7)).
    TypeId record(const ast::Expr& e, TypeId t) {
        t = t_->strip_refinements(t);
        out_->exprs[&e] = t;
        return t;
    }

    // ---- Literals: they take the expected type (keel-types(7))

    // An unsuffixed integer literal, or one negated: its type comes from the other side.
    static const ast::LitExpr* flexible(const ast::Expr& e, bool& negative) {
        negative = false;
        const ast::Expr* x = &e;
        if (x->kind == ExprKind::Unary && as<ast::UnaryExpr>(*x).op == ast::UnOp::Neg) {
            negative = true;
            x = as<ast::UnaryExpr>(*x).operand;
        }
        if (x->kind != ExprKind::Int) {
            return nullptr;
        }
        return &as<ast::LitExpr>(*x);
    }
    // Made only of unsuffixed literals (keel-types(7)): `1`, `-1`, `(1 + 2)`, `{ 0 }`,
    // `if c { 0 } else { 1 }`. Such an expression takes its type from whatever it meets.
    [[nodiscard]] bool is_flexible(const ast::Expr& e) const {
        bool negative = false;
        if (const ast::LitExpr* lit = flexible(e, negative)) {
            return !parse_int(names_->str(lit->text)).suffix;
        }
        switch (e.kind) {
        case ExprKind::Paren:
            return is_flexible(*as<ast::ParenExpr>(e).inner);
        case ExprKind::Block: {
            const ast::Expr* tail = as<ast::BlockExpr>(e).tail;
            return tail != nullptr && is_flexible(*tail);
        }
        case ExprKind::If: {
            const auto& i = as<ast::IfExpr>(e);
            return i.otherwise != nullptr && is_flexible(*i.then) && is_flexible(*i.otherwise);
        }
        case ExprKind::Binary: {
            const auto& b = as<ast::BinaryExpr>(e);
            return is_arith(b.op) && is_flexible(*b.lhs) && is_flexible(*b.rhs);
        }
        case ExprKind::Unary:
            return as<ast::UnaryExpr>(e).op == ast::UnOp::Not &&
                   is_flexible(*as<ast::UnaryExpr>(e).operand);
        case ExprKind::Int:
        case ExprKind::Str:
        case ExprKind::Byte:
        case ExprKind::Bool:
        case ExprKind::Name:
        case ExprKind::Result:
        case ExprKind::Cast:
        case ExprKind::Chain:
        case ExprKind::Call:
        case ExprKind::Field:
        case ExprKind::Index:
        case ExprKind::Try:
        case ExprKind::Array:
        case ExprKind::Repeat:
        case ExprKind::Old:
        case ExprKind::Quant:
        case ExprKind::Asm:
        case ExprKind::SelfValue:
        case ExprKind::StructLit:
        case ExprKind::Match:
        case ExprKind::Error:
            break;
        }
        return false;
    }

    // An unsuffixed literal where a `T: Int` is expected: in a contract, a mathematical integer;
    // in compiled code, a T, if every integer type holds it (0 to 127).
    TypeId param_literal(const ast::Expr& e, const ast::LitExpr& lit, const Literal& value,
                         bool negative, TypeId expected) {
        if (spec_) {
            return record(e, t_->math(false)); // in a contract, an integer is an integer
        }
        if (negative || value.overflow || value.value > 127) {
            report(Code::T0001, e.span, "a literal of a `T: Int` fits every integer type: 0 to 127",
                   std::string("use `T.MIN` or `T.MAX`, or a cast `n as T` with what bounds it"));
            return record(e, t_->error());
        }
        if (&e != static_cast<const ast::Expr*>(&lit)) {
            record(lit, expected);
        }
        return record(e, expected);
    }

    // An integer literal (maybe negated) checked against `expected`.
    TypeId int_literal(const ast::Expr& e, const ast::LitExpr& lit, bool negative,
                       std::optional<TypeId> expected) {
        const std::string_view text = names_->str(lit.text);
        const Literal value = parse_int(text);
        TypeId t = t_->integer(value.suffix.value_or(IntKind::I32));
        const bool int_expected = expected && ((*t_)[*expected].kind == TypeKind::Int ||
                                               (*t_)[*expected].kind == TypeKind::MathInt);
        if (!value.suffix && expected && int_param(*expected)) { // std.num(3), KEEL-091
            return param_literal(e, lit, value, negative, *expected);
        }
        if (!value.suffix && int_expected) {
            t = *expected; // the literal takes the expected type
        } else if (expected && !lenient(*expected) && (*t_)[*expected].kind != TypeKind::Int &&
                   (*t_)[*expected].kind != TypeKind::MathInt) {
            report(Code::T0001, e.span,
                   "expected `" + t_->name(*expected) + "`, found an integer literal");
            return record(e, t_->error());
        }
        const Type& ty = (*t_)[t];
        if (ty.kind == TypeKind::MathInt && value.overflow) { // BUG-0044: no silent wrap
            report(
                Code::T0001, e.span,
                "the literal `" + std::string(text) +
                    "` is larger than a literal can be: " + "18446744073709551615 (u64.MAX)",
                std::string("write a larger number as an expression: `2 * 9223372036854775808`"));
            return record(e, t_->error());
        }
        // A suffixed literal that does not fit was the lexer's L0004, unless it is the one value
        // the lexer lets through for negation (`128i8`): one mistake, one message.
        const IntKind k = ty.int_kind;
        const bool lexer_accepted =
            fits(k, value.value, false) || (int_info(k).is_signed && fits(k, value.value, true));
        const bool lexer_reported = value.suffix && (value.overflow || !lexer_accepted);
        if (lexer_reported) {
            return record(e, t_->error());
        }
        if (ty.kind == TypeKind::Int &&
            (value.overflow || !fits(ty.int_kind, value.value, negative))) {
            report(Code::T0001, e.span,
                   "the literal `" + std::string(negative ? "-" : "") + std::string(text) +
                       "` does not fit `" + t_->name(t) + "`",
                   "use a wider type");
            return record(e, t_->error());
        }
        if (&e != static_cast<const ast::Expr*>(&lit)) {
            record(lit, t);
        }
        return record(e, expected ? expect(*expected, t, e.span) : t);
    }

    // ---- check: an expected type pushed down

    [[nodiscard]] bool ref_to_literal(const ast::Expr& e, TypeId expected) const {
        return e.kind == ExprKind::Unary && as<ast::UnaryExpr>(e).op == ast::UnOp::Ref &&
               (*t_)[expected].kind == TypeKind::Ref && !(*t_)[expected].is_mut &&
               is_flexible(*as<ast::UnaryExpr>(e).operand);
    }

    TypeId check(const ast::Expr& e, TypeId expected) {
        expected = t_->strip_refinements(expected);
        if (variant_target(e) || bare_variant(e) != nullptr) { // `Some(7)`, `Circle(r)`, `None`
            return expect(expected, record(e, variant(e, expected)), e.span);
        }
        if (e.kind == ExprKind::Match) {
            return record(e, match(as<ast::MatchExpr>(e), expected));
        }
        if (e.kind == ExprKind::Call) { // `seq.empty()` takes its element type from here
            if (const auto t = spec_constructor(as<ast::CallExpr>(e), expected)) {
                return expect(expected, record(e, *t), e.span);
            }
            // a generic's type arguments may come from here too (KEEL-027)
            return expect(expected, record(e, call(as<ast::CallExpr>(e), expected)), e.span);
        }
        if (e.kind == ExprKind::StructLit) { // `let p: Pair<u8, bool> = Pair { ... }`
            return expect(expected, record(e, struct_literal(as<ast::StructLitExpr>(e), expected)),
                          e.span);
        }
        bool negative = false;
        if (const ast::LitExpr* lit = flexible(e, negative)) {
            return int_literal(e, *lit, negative, expected);
        }
        if (ref_to_literal(e, expected)) { // `x.cmp(&5)`: the 5 is what `&` wants
            const TypeId inner = check(*as<ast::UnaryExpr>(e).operand, (*t_)[expected].params[0]);
            return record(e, t_->ref(inner, false));
        }

        if (e.kind == ExprKind::Paren) {
            return record(e, check(*as<ast::ParenExpr>(e).inner, expected));
        }
        if (e.kind == ExprKind::Block) {
            return record(e, block(as<ast::BlockExpr>(e), expected));
        }
        if (e.kind == ExprKind::Array && (*t_)[expected].kind == TypeKind::Array) {
            const TypeId found = record(e, array_literal(as<ast::ArrayExpr>(e), expected));
            return expect(expected, found, e.span); // the length must match too
        }
        if (e.kind == ExprKind::Repeat && (*t_)[expected].kind == TypeKind::Array) {
            // `[0; CAP]` where a `[u32; 64]` is expected: the value takes the element type
            const auto& rp = as<ast::RepeatExpr>(e);
            const TypeId elem = (*t_)[expected].params[0];
            const TypeId value = check(*rp.value, elem);
            repeat_copies(*rp.value, value);
            const auto len = length(*rp.count);
            const TypeId found =
                record(e, len && !lenient(value) ? t_->array_of(elem, *len) : t_->error());
            return expect(expected, found, e.span);
        }
        if (e.kind == ExprKind::If) {
            return record(e, if_expr(as<ast::IfExpr>(e), expected));
        }
        if (e.kind == ExprKind::Binary && expected_arith(as<ast::BinaryExpr>(e), expected)) {
            return record(e, expected);
        }
        const TypeId found = infer(e); // records the type found, not the one expected
        return expect(expected, found, e.span);
    }

    // Arithmetic takes the expected type into both sides; a shift into its left (true: done).
    bool expected_arith(const ast::BinaryExpr& b, TypeId expected) {
        if (is_arith(b.op) && (*t_)[expected].kind == TypeKind::Int && !spec_) {
            (void)check(*b.lhs, expected);
            (void)check(*b.rhs, expected);
            return true;
        }
        if (is_shift(b.op) && (*t_)[expected].kind == TypeKind::Int) {
            (void)check(*b.lhs, expected); // the shift amount keeps its own type
            (void)integer(*b.rhs, infer(*b.rhs));
            return true;
        }
        return false;
    }

    // ---- infer: a type pulled up

    TypeId infer(const ast::Expr& e) {
        bool negative = false;
        if (const ast::LitExpr* lit = flexible(e, negative)) {
            return int_literal(e, *lit, negative, std::nullopt);
        }
        return record(e, infer_kind(e));
    }

    TypeId infer_kind(const ast::Expr& e) {
        switch (e.kind) {
        case ExprKind::Int:
            return t_->error(); // reached through flexible()
        case ExprKind::Bool:
            return t_->boolean();
        case ExprKind::Str:
            return t_->str();
        case ExprKind::Byte:
            return t_->integer(IntKind::U8);
        case ExprKind::Name:
            return name(e);
        case ExprKind::Result:
            return ret_;
        case ExprKind::Paren:
            return infer(*as<ast::ParenExpr>(e).inner);
        case ExprKind::Block:
            return block(as<ast::BlockExpr>(e), std::nullopt);
        case ExprKind::If:
            return if_expr(as<ast::IfExpr>(e), std::nullopt);
        case ExprKind::Unary:
            return unary(as<ast::UnaryExpr>(e));
        case ExprKind::Cast:
            return cast(as<ast::CastExpr>(e));
        case ExprKind::Binary:
            return binary(as<ast::BinaryExpr>(e));
        case ExprKind::Chain:
            return chain(as<ast::ChainExpr>(e));
        case ExprKind::Call:
            if (variant_target(e) || bare_variant(e) != nullptr) {
                return variant(e, std::nullopt);
            }
            return call(as<ast::CallExpr>(e));
        case ExprKind::Field:
            if (variant_target(e)) {
                return variant(e, std::nullopt);
            }
            return field(as<ast::FieldExpr>(e));
        case ExprKind::Old:
            return infer(*as<ast::OldExpr>(e).inner);
        case ExprKind::Quant:
            return quantifier(as<ast::QuantExpr>(e));
        case ExprKind::Asm:
            return asm_expr(as<ast::AsmExpr>(e));
        case ExprKind::SelfValue: {
            const resolve::Use* use = r_->use_of(&e);
            return use != nullptr && use->def.valid() ? def_type(use->def) : t_->error();
        }
        case ExprKind::StructLit:
            return struct_literal(as<ast::StructLitExpr>(e), std::nullopt);
        case ExprKind::Match:
            return match(as<ast::MatchExpr>(e), std::nullopt);
        case ExprKind::Try:
            return try_expr(as<ast::TryExpr>(e));
        case ExprKind::Index:
        case ExprKind::Array:
        case ExprKind::Repeat:
            return later_wave(e);
        case ExprKind::Error:
            return t_->error();
        }
        return t_->error();
    }

    // Typed by KEEL-024 and KEEL-026: walk the children, so their mistakes are still found.
    TypeId later_wave(const ast::Expr& e) {
        if (e.kind == ExprKind::Index) {
            return index(as<ast::IndexExpr>(e));
        }
        if (e.kind == ExprKind::Array) {
            return array_literal(as<ast::ArrayExpr>(e), std::nullopt);
        }
        if (e.kind == ExprKind::Repeat) {
            const auto& rp = as<ast::RepeatExpr>(e);
            const TypeId elem = infer(*rp.value);
            repeat_copies(*rp.value, elem);
            const auto len = length(*rp.count);
            return len && !lenient(elem) ? t_->array_of(elem, *len) : t_->error();
        }
        return t_->opaque();
    }

    // `e?` (keel-control(7) THE ? OPERATOR, KEEL-027): the value of `Some(v)` or `Ok(v)`, else
    // the function returns `None` or `Err(e)`, which its return type must hold as it is.
    TypeId try_expr(const ast::TryExpr& t) {
        const TypeId inner = infer(*t.inner);
        if (lenient(inner) || lenient(ret_)) {
            return t_->opaque();
        }
        const Span at = t.span;
        if (spec_) {
            report(Code::T0001, at,
                   "`?` returns from the function, so it is not for contracts or "
                   "spec code",
                   std::string("match on the value instead"));
            return t_->error();
        }
        const auto prelude = [&](TypeId x) -> std::string {
            const Type& k = (*t_)[t_->strip_refinements(x)];
            if (k.kind != TypeKind::Adt || r_->defs[k.def].decl != nullptr) {
                return {};
            }
            const std::string n(names_->str(r_->defs[k.def].name));
            return n == "Option" || n == "Result" ? n : std::string();
        };
        const std::string kind = prelude(inner);
        if (kind.empty()) {
            report(Code::T0001, at,
                   "`?` is for an `Option` or a `Result`, not `" + t_->name(inner) + "`",
                   std::string("match on it instead"));
            return t_->error();
        }
        const Type it = (*t_)[t_->strip_refinements(inner)];
        const Type rt = (*t_)[t_->strip_refinements(ret_)];
        if (prelude(ret_) != kind) {
            report(Code::T0001, at,
                   "`?` on " +
                       std::string(kind == "Option" ? "an `Option` returns `None`"
                                                    : "a `Result` returns `Err(e)`") +
                       ", but this function returns `" + t_->name(ret_) + "`",
                   "use it in a function returning `" + kind + "<...>`, or match on the value");
            return t_->error();
        }
        if (kind == "Result" && it.params.size() == 2 && rt.params.size() == 2 &&
            t_->strip_refinements(it.params[1]) != t_->strip_refinements(rt.params[1])) {
            report(Code::T0001, at,
                   "`?` would return an error of type `" + t_->name(it.params[1]) +
                       "`, but this function's errors are `" + t_->name(rt.params[1]) + "`",
                   std::string("there is no conversion: match on the value and make the error "
                               "yourself"));
            return t_->error();
        }
        return it.params.empty() ? t_->error() : it.params[0];
    }

    // What an array or slice holds, through any references; nothing for other types.
    [[nodiscard]] std::optional<TypeId> element(TypeId t) const {
        while ((*t_)[t].kind == TypeKind::Ref) {
            t = (*t_)[t].params[0];
        }
        const TypeKind k = (*t_)[t].kind;
        if (k == TypeKind::Array || k == TypeKind::Slice) {
            return (*t_)[t].params[0];
        }
        if (k == TypeKind::Str) {
            return t_->integer(IntKind::U8); // a str is its bytes
        }
        return std::nullopt;
    }

    // a[i] is an element (i a usize); a[lo..hi] a slice.
    TypeId index(const ast::IndexExpr& i) {
        const TypeId base = infer(*i.base);
        if (const auto t = spec_index(i, base)) {
            return *t;
        }
        const auto elem = element(base);
        const bool sliced =
            i.index->kind == ExprKind::Binary && is_range(as<ast::BinaryExpr>(*i.index).op);
        const TypeId usize = t_->integer(IntKind::Usize);
        if (sliced) {
            const auto& r = as<ast::BinaryExpr>(*i.index);
            (void)check(*r.lhs, usize);
            (void)check(*r.rhs, usize);
            record(*i.index, t_->range(usize));
        } else {
            (void)check(*i.index, usize);
        }
        if (!elem) {
            if (!lenient(base)) {
                report(Code::T0001, i.base->span,
                       "`" + t_->name(base) + "` cannot be indexed: it is not an array or a slice");
                return t_->error();
            }
            return t_->opaque();
        }
        if (sliced && (*t_)[deref(base)].kind == TypeKind::Str) {
            return t_->str(); // std.str(3): a str's slice is a str, at proven boundaries (V0016)
        }
        return sliced ? t_->slice(*elem) : *elem;
    }

    // `s[i]`, `s[a..b]` of a seq (int indices), `m[k]` of a map (std.spec(3)).
    std::optional<TypeId> spec_index(const ast::IndexExpr& i, TypeId base) {
        const Type b = (*t_)[deref(base)];
        if (b.kind != TypeKind::Seq && b.kind != TypeKind::Map) {
            return std::nullopt;
        }
        if (b.kind == TypeKind::Map) {
            (void)check(*i.index, b.params[0]);
            return b.params[1];
        }
        const TypeId math_int = t_->math(false);
        if (i.index->kind == ExprKind::Binary && is_range(as<ast::BinaryExpr>(*i.index).op)) {
            const auto& r = as<ast::BinaryExpr>(*i.index);
            (void)check(*r.lhs, math_int);
            (void)check(*r.rhs, math_int);
            record(*i.index, t_->range(math_int));
            return t_->seq(b.params[0]);
        }
        (void)check(*i.index, math_int);
        return b.params[0];
    }

    // [a, b, c]: the elements share a type, which an expected [T; n] can set.
    TypeId array_literal(const ast::ArrayExpr& a, std::optional<TypeId> expected) {
        std::optional<TypeId> elem;
        const ast::Expr* anchor = nullptr; // the element whose type the others must have
        if (expected && (*t_)[*expected].kind == TypeKind::Array) {
            elem = (*t_)[*expected].params[0];
        } else {
            for (const ast::Expr* x : a.elems) { // the first that is not made only of literals
                if (!is_flexible(*x)) {
                    anchor = x;
                    break;
                }
            }
            if (anchor == nullptr && !a.elems.empty()) {
                anchor = a.elems[0];
            }
            if (anchor != nullptr) {
                elem = infer(*anchor);
            }
        }
        if (!elem) {
            report(Code::T0001, a.span, "the element type of `[]` is unknown here",
                   "give it a type: `let a: [u8; 0] = []`");
            return t_->error();
        }
        bool failed = lenient(*elem);
        for (const ast::Expr* x : a.elems) {
            if (x == anchor) {
                continue;
            }
            if (failed) { // one mistake, one message: the rest are only inferred (BUG-0023)
                (void)infer(*x);
                continue;
            }
            failed = (*t_)[check(*x, *elem)].kind == TypeKind::Error;
        }
        return failed ? t_->error() : t_->array(*elem, a.elems.size());
    }

    TypeId name(const ast::Expr& e) {
        const resolve::Use* use = r_->use_of(&e);
        if (use == nullptr) {
            return t_->error(); // N0001 was reported
        }
        if (use->deferred) {
            return variant(e, std::nullopt); // a bare variant with nothing expected: N0001
        }
        if (!use->def.valid()) {
            return t_->error(); // defined twice: N0002
        }
        const resolve::Def& d = r_->defs[use->def];
        switch (d.kind) {
        case DefKind::Variant:
            return variant(e, std::nullopt);
        case DefKind::SelfParam:
        case DefKind::Param:
        case DefKind::Local:
        case DefKind::Const:
        case DefKind::Field:
        case DefKind::Fn:
        case DefKind::SpecFn:
        case DefKind::Lemma:
            return def_type(use->def);
        case DefKind::BuiltinFn:
            return builtin_fn(names_->str(d.name));
        case DefKind::ConstParam: // a length, and a usize value (KEEL-125)
            return t_->integer(IntKind::Usize);
        case DefKind::BuiltinType:
        case DefKind::TypeParam:
        case DefKind::SelfType:
            report(Code::T0001, e.span,
                   "expected a value, found the type `" + std::string(names_->str(d.name)) + "`");
            return t_->error();
        case DefKind::Struct:
        case DefKind::Enum:
        case DefKind::Alias:
            report(Code::T0001, e.span,
                   "expected a value, found the type `" + std::string(names_->str(d.name)) + "`",
                   d.kind == DefKind::Struct
                       ? std::optional<std::string>("build one with `" +
                                                    std::string(names_->str(d.name)) +
                                                    " { field: value, ... }`")
                       : std::nullopt);
            return t_->error();
        case DefKind::Law:
        case DefKind::Trait:
        case DefKind::Test:
        case DefKind::Import:
            return t_->opaque();
        }
        return t_->opaque();
    }

    TypeId builtin_fn(std::string_view name) {
        if (name == "panic") {
            return t_->fn({t_->str()}, t_->never());
        }
        if (name == "unreachable") {
            return t_->fn({}, t_->never());
        }
        if (name == "expect") {
            return t_->fn({t_->boolean()}, t_->unit());
        }
        return t_->opaque(); // min, max: generic (KEEL-029)
    }

    TypeId unary(const ast::UnaryExpr& u) {
        switch (u.op) {
        case ast::UnOp::Neg:
            return integer(*u.operand, infer(*u.operand));
        case ast::UnOp::Not: {
            const TypeId t = infer(*u.operand);
            if ((*t_)[t].kind == TypeKind::Bool || is_integer(t)) {
                return t;
            }
            report(Code::T0001, u.operand->span,
                   "expected `bool` or an integer, found `" + t_->name(t) + "`");
            return t_->error();
        }
        case ast::UnOp::Ref:
        case ast::UnOp::RefMut: {
            const TypeId t = infer(*u.operand);
            if (packed_field(*u.operand)) { // keel-layout(7) @packed: it may be unaligned
                report(Code::T0001, u.span, "a reference to a field of a `@packed` struct",
                       std::string("the field may be unaligned: copy it out (`let v = h.len`), "
                                   "and write it back by value"));
            }
            return t_->ref(t, u.op == ast::UnOp::RefMut);
        }
        case ast::UnOp::Deref: {
            const TypeId r = infer(*u.operand);
            if ((*t_)[r].kind == TypeKind::Ref) {
                return (*t_)[r].params[0];
            }
            if (is_ptr(r)) { // keel-trusted(7)
                trusted_only(u.span, "reading or writing through a raw pointer");
                const TypeId to = (*t_)[r].params[0];
                std::unordered_set<resolve::DefId> seen;
                if (!lenient(to) && !copyable(to, seen)) {
                    report(Code::T0001, u.span,
                           "`*` through a raw pointer needs a Copy type, not `" + t_->name(to) +
                               "`",
                           std::string("make a slice of it with `slice_from_raw`"));
                }
                return to;
            }
            if (!lenient(r)) {
                report(Code::T0001, u.operand->span,
                       "`*` needs a reference, found `" + t_->name(r) + "`");
                return t_->error();
            }
            return t_->opaque();
        }
        }
        return t_->error();
    }

    TypeId cast(const ast::CastExpr& c) {
        const TypeId to = lower(*c.type);
        const TypeId from = is_ptr(to) && is_flexible(*c.value) // `0x1000 as *u32`: an address
                                ? check(*c.value, t_->integer(IntKind::Usize))
                                : infer(*c.value);
        if (is_ptr(from) || is_ptr(to)) {
            return pointer_cast(c, from, to);
        }
        if (!is_integer(from)) {
            report(Code::T0001, c.value->span,
                   "`as` converts between integer types; `" + t_->name(from) + "` is not one");
            return to;
        }
        if (!is_integer(to)) {
            report(Code::T0001, c.type->span,
                   "`as` converts between integer types; `" + t_->name(to) + "` is not one");
            return t_->error();
        }
        return to;
    }

    // keel-trusted(7): `&x as *T`, `&mut x as *mut T`, `p as *T` for a `*mut T`, `p as usize` and
    // `n as *T`; each trusted code's.
    TypeId pointer_cast(const ast::CastExpr& c, TypeId from, TypeId to) {
        trusted_only(c.span, "a cast to or from a raw pointer");
        if (lenient(from) || lenient(to)) {
            return to;
        }
        const Type f = (*t_)[from];
        const Type t = (*t_)[to];
        const auto usize = [&](const Type& x) {
            return x.kind == TypeKind::Int && x.int_kind == IntKind::Usize;
        };
        bool ok = false;
        if (t.kind == TypeKind::Ptr) {
            const bool same_to =
                (f.kind == TypeKind::Ref || f.kind == TypeKind::Ptr) && f.params[0] == t.params[0];
            ok = (same_to && (f.is_mut || !t.is_mut)) || usize(f);
        } else if (f.kind == TypeKind::Ptr) {
            ok = usize(t);
        }
        if (!ok) {
            report(Code::T0001, c.span,
                   "`" + t_->name(from) + "` cannot become `" + t_->name(to) + "`",
                   std::string("a raw pointer comes from `&x as *T` or `&mut x as *mut T`, or an "
                               "address `n as *T`; it becomes `*T` or `usize` (keel-trusted(7))"));
            return t_->error();
        }
        return to;
    }

    // `slice_from_raw(p, n)` and `slice_from_raw_mut(p, n)` (keel-trusted(7)): `&[T]` and
    // `&mut [T]` of the `n` elements at `p`.
    std::optional<TypeId> raw_slice(const ast::CallExpr& c) {
        const resolve::Use* use = r_->use_of(c.callee);
        if (use == nullptr || !use->def.valid() || r_->defs[use->def].kind != DefKind::BuiltinFn) {
            return std::nullopt;
        }
        const std::string_view name = names_->str(r_->defs[use->def].name);
        if (name != "slice_from_raw" && name != "slice_from_raw_mut") {
            return std::nullopt;
        }
        const bool mut = name == "slice_from_raw_mut";
        record(*c.callee, t_->opaque());
        trusted_only(c.span, "`" + std::string(name) + "`");
        if (c.args.size() != 2) {
            report(Code::T0002, c.span,
                   "`" + std::string(name) + "` takes a pointer and a length: 2 arguments, not " +
                       std::to_string(c.args.size()));
            return t_->error();
        }
        const TypeId p = infer(*c.args[0]);
        (void)check(*c.args[1], t_->integer(IntKind::Usize));
        if (lenient(p)) {
            return t_->opaque();
        }
        if (!is_ptr(p) || (mut && !(*t_)[p].is_mut)) {
            report(Code::T0001, c.args[0]->span,
                   std::string("expected `") + (mut ? "*mut T" : "*T") + "`, found `" +
                       t_->name(p) + "`");
            return t_->error();
        }
        out_->raw_slices.insert(&c);
        return t_->ref(t_->slice((*t_)[p].params[0]), mut);
    }

    // Two operands of one type. A literal takes the other's type, whichever side it is on.
    std::pair<TypeId, TypeId> operands(const ast::Expr& lhs, const ast::Expr& rhs) {
        const auto built = [&](const ast::Expr& e) { // a variant takes the other side's type
            return variant_target(e) || bare_variant(e) != nullptr;
        };
        if ((is_flexible(lhs) || built(lhs)) && !is_flexible(rhs) && !built(rhs)) {
            const TypeId rt = infer(rhs);
            return {check_operand(lhs, rt), rt};
        }
        const TypeId lt = infer(lhs);
        return {lt, check_operand(rhs, lt)};
    }
    // `e` against an operand type that may itself be wrong (then `e` is inferred, unchecked).
    TypeId check_operand(const ast::Expr& e, TypeId t) {
        return lenient(t) ? infer(e) : check(e, t);
    }

    // `s + t` on sequences in specs (KEEL-096); otherwise the left side's type, if inferred.
    std::optional<TypeId> concat(const ast::BinaryExpr& b, std::optional<TypeId>& lhs_known) {
        if (b.op != BinOp::Add || !spec_ || is_flexible(*b.lhs)) {
            return std::nullopt;
        }
        lhs_known = infer(*b.lhs);
        if ((*t_)[*lhs_known].kind != TypeKind::Seq) {
            return std::nullopt;
        }
        (void)check(*b.rhs, *lhs_known);
        out_->spec_ops[&b] = hir::SpecOp::SeqConcat;
        return lhs_known;
    }

    // `a << n`: the left side's type; the shift amount keeps its own.
    TypeId shift(const ast::BinaryExpr& b) {
        const TypeId lt = integer(*b.lhs, infer(*b.lhs));
        (void)integer(*b.rhs, is_flexible(*b.rhs) ? check_operand(*b.rhs, lt) : infer(*b.rhs));
        return lt;
    }

    TypeId binary(const ast::BinaryExpr& b) {
        if (is_logic(b.op)) {
            (void)check(*b.lhs, t_->boolean());
            (void)check(*b.rhs, t_->boolean());
            return t_->boolean();
        }
        if (is_shift(b.op)) {
            return shift(b);
        }
        std::optional<TypeId> lhs_known;
        if (const auto t = concat(b, lhs_known)) {
            return *t;
        }
        if (is_arith(b.op) || is_range(b.op) || !is_equality(b.op)) {
            return numeric(b, lhs_known);
        }
        return equality(b);
    }

    // Arithmetic, ranges and ordering: integers only, or a `T: Ord` for ordering (KEEL-027).
    TypeId numeric(const ast::BinaryExpr& b, std::optional<TypeId>& lhs_known) {
        if (!is_arith(b.op) && !is_range(b.op)) {
            if (const auto t = ordering_on_param(b, lhs_known)) {
                return *t;
            }
        }
        // check the left first so a wrong operand is reported once, at itself
        const bool lhs_first = !is_flexible(*b.lhs) || is_flexible(*b.rhs);
        const ast::Expr& first = lhs_first ? *b.lhs : *b.rhs;
        const ast::Expr& second = lhs_first ? *b.rhs : *b.lhs;
        const TypeId t = integer(first, lhs_known && lhs_first ? *lhs_known : infer(first));
        const TypeId t2 = check_operand(second, t);
        if (is_range(b.op)) {
            return lenient(t) ? t_->opaque() : t_->range(t);
        }
        if (!is_arith(b.op)) {
            return t_->boolean();
        }
        if (spec_ && is_wrapping(b.op)) { // the second side's own type, not what it widened to
            const auto own = out_->exprs.find(&second);
            return wrapping_in_spec(b, t, own != out_->exprs.end() ? own->second : t2);
        }
        return spec_ && !lenient(t) ? t_->math(false) : t; // mathematical in specs
    }

    // `+% -% *%` in a contract or ghost code wrap at their operands' machine type, as in code
    // (keel-arith(7) WRAPPING ARITHMETIC): not mathematical, and not on `int`, which has no width.
    TypeId wrapping_in_spec(const ast::BinaryExpr& b, TypeId t, TypeId t2) {
        if (lenient(t) || lenient(t2)) {
            return t;
        }
        const std::string op(ast::spelling(b.op));
        if ((*t_)[t_->base(t)].kind != TypeKind::Int || (*t_)[t_->base(t2)].kind != TypeKind::Int) {
            report(Code::T0001, b.op_span,
                   "`" + op + "` wraps at a machine integer's width, and `int` has none",
                   "give it machine integers, such as `(x as u32) " + op + " 1`, or use `" +
                       op.substr(0, 1) + "` for the true result");
            return t_->error();
        }
        if (t_->base(t) != t_->base(t2)) {
            report(Code::T0001, b.op_span,
                   "`" + op + "` needs both sides of one type, not `" + t_->name(t) + "` and `" +
                       t_->name(t2) + "`",
                   "convert one with `as`: it wraps at that type's width (keel-arith(7))");
            return t_->error();
        }
        return t; // the machine type: the prover wraps at its width
    }

    // `a < b` on a generic's `T`: with `T: Ord`, in code and contracts alike (keel-generics(7)).
    // The left side's type is left in `lhs_known`, so it is inferred (and reported) once.
    std::optional<TypeId> ordering_on_param(const ast::BinaryExpr& b,
                                            std::optional<TypeId>& lhs_known) {
        if (lhs_known || is_flexible(*b.lhs)) {
            return std::nullopt; // the integer path below types a flexible side from the other
        }
        const TypeId lt = infer(*b.lhs);
        lhs_known = lt;
        const Type& x = (*t_)[t_->base(lt)];
        if (x.kind == TypeKind::Adt && has_impl(out_->ord_trait, lt)) { // its `cmp` (KEEL-028)
            (void)check_operand(*b.rhs, lt);
            out_->trait_ops[&b] = out_->ord_trait;
            return t_->boolean();
        }
        if (x.kind != TypeKind::Param) {
            return std::nullopt;
        }
        (void)check_operand(*b.rhs, lt);
        if (out_->ord_trait.valid()) {
            out_->trait_ops[&b] =
                out_->ord_trait; // lowering: the instance's `cmp`, or the machine's
        }
        if (x.len >= bounds_.size() || !bounds_[x.len].ord) {
            report(Code::T0001, b.op_span,
                   "`" + std::string(ast::spelling(b.op)) + "` on `" + t_->name(lt) + "` needs `" +
                       t_->name(lt) + ": Ord`",
                   std::string("write the bound where `") + t_->name(lt) +
                       "` is declared (keel-generics(7) BOUNDS)");
            return t_->error();
        }
        return t_->boolean();
    }

    // == and !=: any type, both the same; in executable code not on structs (keel-types(7)).
    TypeId equality(const ast::BinaryExpr& b) {
        const auto [lt, rt] = operands(*b.lhs, *b.rhs); // == and !=: any type, both the same
        std::unordered_set<resolve::DefId> seen;
        if (!spec_ && !lenient(lt) && !lenient(rt) && out_->eq_trait.valid()) {
            // in compiled code, `==` on a type with `impl Eq`, or on a `T: Eq`, calls `eq`
            // (keel-generics(7) OPERATORS AND EQUALITY); in contracts it is identity
            const TypeKind k = (*t_)[t_->base(lt)].kind;
            if (k == TypeKind::Adt && has_impl(out_->eq_trait, lt)) {
                out_->trait_ops[&b] = out_->eq_trait;
                return t_->boolean();
            }
            if (k == TypeKind::Param) {
                out_->trait_ops[&b] = out_->eq_trait;
            }
        }
        if (!spec_ && !lenient(lt) && !lenient(rt) && (*t_)[t_->base(lt)].kind == TypeKind::Param &&
            !comparable(lt, seen)) {
            report(Code::T0001, b.op_span,
                   "`" + std::string(ast::spelling(b.op)) + "` on `" + t_->name(lt) +
                       "` in executable code needs `" + t_->name(lt) + ": Eq`",
                   std::string("write the bound where `") + t_->name(lt) +
                       "` is declared, or compare it in a contract (keel-generics(7) BOUNDS)");
            return t_->error();
        }
        if (!spec_ && !lenient(lt) && !lenient(rt) && !comparable(lt, seen)) {
            report(Code::T0001, b.op_span,
                   "`" + std::string(ast::spelling(b.op)) + "` on `" + t_->name(lt) +
                       "` is for contracts and ghost code: executable code compares it field by "
                       "field",
                   std::string("compare the fields, or check it in an `ensures` or `assert`"));
            return t_->error();
        }
        return t_->boolean();
    }

    TypeId chain(const ast::ChainExpr& c) {
        bool ordering = false;
        for (const BinOp op : c.ops) {
            ordering = ordering || !is_equality(op);
        }
        // the type comes from the first operand that is not a literal
        std::size_t anchor = 0;
        while (anchor < c.operands.size() && is_flexible(*c.operands[anchor])) {
            ++anchor;
        }
        TypeId t = t_->integer(IntKind::I32);
        if (anchor < c.operands.size()) {
            t = infer(*c.operands[anchor]);
            if (ordering) {
                t = integer(*c.operands[anchor], t);
            }
        }
        for (std::size_t i = 0; i < c.operands.size(); ++i) {
            if (i != anchor || anchor == c.operands.size()) {
                (void)check_operand(*c.operands[i], t);
            }
        }
        return t_->boolean();
    }

    TypeId call(const ast::CallExpr& c, std::optional<TypeId> expected = std::nullopt) {
        if (const auto t = spec_constructor(c, std::nullopt)) {
            return *t;
        }
        if (const auto t = raw_slice(c)) {
            return *t;
        }
        if (const auto t = layout_query(c)) {
            return *t;
        }
        if (const auto t = method_call(c, expected)) {
            return *t;
        }
        TypeId callee = infer(*c.callee);
        if (const resolve::Use* use = r_->use_of(c.callee); use != nullptr && use->def.valid()) {
            callee = instance(c, use->def, callee, std::nullopt, expected); // KEEL-027
            record(*c.callee, callee);
        } else if (const auto t = out_->targets.find(c.callee); t != out_->targets.end()) {
            // `Vec.new()`: a function of a generic type takes the type's arguments from what is
            // expected and from its arguments, as a generic function does (KEEL-074)
            callee = instance(c, t->second, callee, std::nullopt, expected);
            record(*c.callee, callee);
        } else if (!c.type_args.empty() && !lenient(callee)) {
            report(Code::T0001, c.type_args.front()->span, "this takes no type arguments",
                   std::string("leave out `::<...>`"));
        }
        const Type& ft = (*t_)[callee];
        if (ft.kind != TypeKind::Fn) {
            for (const ast::Expr* a : c.args) {
                (void)infer(*a);
            }
            if (lenient(callee)) {
                return t_->opaque();
            }
            report(Code::T0003, c.callee->span,
                   "`" + t_->name(callee) + "` is not a function, so it cannot be called");
            return t_->error();
        }
        const std::vector<TypeId> params = ft.params; // copy: interning below may grow the table
        const TypeId ret = ft.ret;
        arguments(c, params);
        return ret;
    }

    // `u32.MAX`; other fields are KEEL-026's.
    // `io.println` after `use std.io`: a W1 built-in (std.io(3)).
    TypeId std_io(const ast::FieldExpr& f) {
        record(*f.base, t_->opaque()); // the module itself is not a value
        const std::string_view member = names_->str(f.field.name);
        if (const auto fn = std_io_function(member)) {
            TypeId param = t_->str();
            if (fn->param == BuiltinParam::U64) {
                param = t_->integer(IntKind::U64);
            } else if (fn->param == BuiltinParam::I64) {
                param = t_->integer(IntKind::I64);
            }
            return t_->fn({param}, t_->unit());
        }
        // keel-modules(7)'s rule: one edit for names up to four letters, two for longer, and
        // nothing on a tie.
        const std::size_t limit = member.size() <= 4 ? 1 : 2;
        std::size_t best = limit + 1;
        std::vector<std::string_view> closest;
        for (const BuiltinFn& b : kStdIo) {
            const std::size_t d = resolve::edit_distance(member, b.name);
            if (d < best) {
                best = d;
                closest = {b.name};
            } else if (d == best) {
                closest.push_back(b.name);
            }
        }
        std::optional<std::string> help;
        if (best <= limit && closest.size() == 1) {
            help = "did you mean `" + std::string(closest[0]) + "`?";
        }
        report(Code::T0004, f.field.span, "`std.io` has no `" + std::string(member) + "`", help);
        return t_->error();
    }

    // A member of a type named as a value: `u8.MAX` of a built-in type, `T.MIN` of a type
    // parameter (KEEL-091). Nothing when the base names neither.
    std::optional<TypeId> type_member(const ast::FieldExpr& f) {
        if (f.base->kind != ExprKind::Name) {
            return std::nullopt;
        }
        const resolve::Use* use = r_->use_of(f.base);
        if (use == nullptr || !use->def.valid()) {
            return std::nullopt;
        }
        if (r_->defs[use->def].kind == DefKind::TypeParam) {
            return param_limit(f, use->def);
        }
        if (r_->defs[use->def].kind != DefKind::BuiltinType) {
            return std::nullopt;
        }
        const std::string_view type_name = names_->str(r_->defs[use->def].name);
        const std::string_view member = names_->str(f.field.name);
        // `seq`, `set` and `map` have no members but their constructors, and are not lowered
        // without their type arguments: that reported a T0001 with no place (BUG-0081).
        const bool spec = type_name == "seq" || type_name == "set" || type_name == "map";
        const TypeId t = spec ? t_->opaque() : builtin_type(type_name);
        record(*f.base, t);
        if ((*t_)[t].kind == TypeKind::Int && (member == "MIN" || member == "MAX")) {
            return t;
        }
        report(Code::T0004, f.field.span,
               "`" + std::string(type_name) + "` has no `" + std::string(member) + "`",
               (*t_)[t].kind == TypeKind::Int
                   ? std::optional<std::string>("integer types have MIN and MAX")
                   : std::nullopt);
        return t_->error();
    }

    TypeId field(const ast::FieldExpr& f) {
        if (is_std_io(*f.base, *r_, *names_)) {
            return std_io(f);
        }
        if (module_item(f)) { // `geom.area`: an item of an imported module (KEEL-025)
            return name(f);
        }
        if (const auto limit = type_member(f)) { // `u8.MAX`, `T.MIN`
            return *limit;
        }
        if (const auto assoc = associated(f)) { // `Ring.new`: a function of the type
            return *assoc;
        }
        const TypeId base = infer(*f.base);
        const TypeKind bk = (*t_)[deref(base)].kind;
        if ((bk == TypeKind::Seq || bk == TypeKind::Set || bk == TypeKind::Map) &&
            names_->str(f.field.name) == "len") {
            return t_->math(false); // std.spec(3): an int
        }
        if (element(base) && names_->str(f.field.name) == "len") {
            return t_->integer(IntKind::Usize);
        }
        const TypeId held = deref(base);
        const Type& ht = (*t_)[held];
        if (ht.kind == TypeKind::Adt && adts_.contains(ht.def)) {
            return member_field(f, held);
        }
        if (!lenient(held)) {
            report(Code::T0004, f.field.span,
                   "`" + t_->name(base) + "` has no field `" +
                       std::string(names_->str(f.field.name)) + "`");
            return t_->error();
        }
        return t_->opaque();
    }

    // ---- Structs, methods and places (KEEL-026; keel-types(7) STRUCTS, keel-functions(7))

    // `p.x` on the struct or enum `held`: the field's type, or T0001 / T0004.
    TypeId member_field(const ast::FieldExpr& f, TypeId held) {
        const resolve::DefId def = (*t_)[held].def;
        const std::vector<TypeId> args = (*t_)[held].params; // a generic struct's (KEEL-027)
        for (const hir::AdtField& fld : adts_.at(def).fields) {
            if (fld.name == f.field.name) {
                visible(fld.def, f.field.span, "field");
                return args.empty() ? fld.type : t_->substitute(fld.type, args);
            }
        }
        const std::string member(names_->str(f.field.name));
        if (method(def, f.field.name) != nullptr) {
            report(Code::T0001, f.field.span,
                   "`" + member + "` is a method: call it, `" + member + "(...)`");
            return t_->error();
        }
        report(Code::T0004, f.field.span, "`" + t_->name(held) + "` has no field `" + member + "`",
               closest_member(def, f.field.name, true));
        return t_->error();
    }

    struct Method {
        Symbol name;
        resolve::DefId def;
        ast::SelfKind self = ast::SelfKind::None;
    };

    [[nodiscard]] TypeId deref(TypeId t) const {
        while ((*t_)[t].kind == TypeKind::Ref || (*t_)[t].kind == TypeKind::Refined) {
            t = (*t_)[t].params[0];
        }
        return t;
    }

    [[nodiscard]] const Method* method(resolve::DefId adt, Symbol name) const {
        const auto it = methods_.find(adt);
        if (it == methods_.end()) {
            return nullptr;
        }
        for (const Method& m : it->second) {
            if (m.name == name) {
                return &m;
            }
        }
        return nullptr;
    }

    // keel-modules(7)'s did-you-mean over a type's fields (if `fields`) and methods.
    std::optional<std::string> closest_member(resolve::DefId adt, Symbol name, bool fields) const {
        std::vector<std::string_view> candidates;
        if (fields) {
            for (const hir::AdtField& f : adts_.at(adt).fields) {
                candidates.push_back(names_->str(f.name));
            }
        }
        if (const auto it = methods_.find(adt); it != methods_.end()) {
            for (const Method& m : it->second) {
                candidates.push_back(names_->str(m.name));
            }
        }
        const std::string_view word = names_->str(name);
        const std::size_t limit = word.size() <= 4 ? 1 : 2;
        std::size_t best = limit + 1;
        std::vector<std::string_view> at_best;
        for (const std::string_view c : candidates) {
            const std::size_t d = resolve::edit_distance(word, c);
            if (d < best) {
                best = d;
                at_best = {c};
            } else if (d == best) {
                at_best.push_back(c);
            }
        }
        if (best <= limit && at_best.size() == 1) {
            return "did you mean `" + std::string(at_best[0]) + "`?";
        }
        return std::nullopt;
    }

    // `T.MIN`, `T.MAX` of a `T: Int` (std.num(3), KEEL-091): each instance's own.
    TypeId param_limit(const ast::FieldExpr& f, resolve::DefId param) {
        const auto p = type_params_.find(param);
        const std::string_view member = names_->str(f.field.name);
        if (p == type_params_.end()) {
            return t_->opaque();
        }
        record(*f.base, t_->opaque()); // the type itself is not a value
        if (int_param(p->second) && (member == "MIN" || member == "MAX")) {
            return p->second;
        }
        report(Code::T0004, f.field.span,
               "`" + std::string(names_->str(r_->defs[param].name)) + "` has no `" +
                   std::string(member) + "`",
               std::string(int_param(p->second) ? "a `T: Int` has MIN and MAX"
                                                : "bound it `Int` for MIN and MAX"));
        return t_->error();
    }

    // `Ring.new`: the base names a struct or enum, the field one of its functions without self.
    std::optional<TypeId> associated(const ast::FieldExpr& f) {
        const resolve::Use* use = type_use(*f.base);
        if (use == nullptr || !use->def.valid()) {
            return std::nullopt;
        }
        const DefKind k = r_->defs[use->def].kind;
        if ((k != DefKind::Struct && k != DefKind::Enum) || !adts_.contains(use->def)) {
            return std::nullopt;
        }
        record(*f.base, t_->opaque()); // the type itself is not a value
        const Method* m = method(use->def, f.field.name);
        const std::string type(names_->str(r_->defs[use->def].name));
        const std::string member(names_->str(f.field.name));
        if (m == nullptr) {
            report(Code::T0004, f.field.span, "`" + type + "` has no function `" + member + "`",
                   closest_member(use->def, f.field.name, false));
            return t_->error();
        }
        visible(m->def, f.field.span, "function");
        if (m->self != ast::SelfKind::None) {
            report(Code::T0001, f.field.span,
                   "`" + member + "` takes `self`: call it on a value, `x." + member + "(...)`");
            return t_->error();
        }
        out_->targets[&f] = m->def;
        return def_type(m->def);
    }

    // `r.m(args)`: a method of r's struct or enum, `self` taken as it asks. Nothing if the callee
    // is not a field of such a value.
    std::optional<TypeId> method_call(const ast::CallExpr& c,
                                      std::optional<TypeId> expected = std::nullopt) {
        if (c.callee->kind != ExprKind::Field || !may_be_method(as<ast::FieldExpr>(*c.callee))) {
            return std::nullopt;
        }
        const auto& f = as<ast::FieldExpr>(*c.callee);
        const TypeId receiver = infer(*f.base);
        if (is_ptr(receiver) && names_->str(f.field.name) == "add") { // keel-trusted(7)
            trusted_only(c.span, "`.add` on a raw pointer");
            record(*c.callee, t_->opaque());
            if (c.args.size() != 1) {
                report(Code::T0002, c.span, "`.add` takes one argument, a `usize`");
                return t_->error();
            }
            (void)check(*c.args[0], t_->integer(IntKind::Usize));
            out_->ptr_adds.insert(&c);
            return receiver;
        }
        const TypeId held = deref(receiver);
        if (auto t = spec_method(c, f, held)) {
            return t;
        }
        if ((*t_)[held].kind == TypeKind::Param) {
            return param_method(c, f, receiver, held);
        }
        const auto key = method_key(held); // a struct's, an enum's, an integer's or bool's
        if (!key) {
            if (lenient(held)) {
                for (const ast::Expr* a : c.args) {
                    (void)infer(*a);
                }
                return t_->opaque();
            }
            return std::nullopt; // not a struct or enum: field() reports it
        }
        const Method* m = method(*key, f.field.name);
        if (m == nullptr || m->self == ast::SelfKind::None) {
            for (const ast::Expr* a : c.args) {
                (void)infer(*a);
            }
            no_method(f, held, m != nullptr);
            return t_->error();
        }
        visible(m->def, f.field.span, "method");
        if (m->self == ast::SelfKind::RefMut) {
            mutable_receiver(f, *m, receiver);
        }
        out_->methods[&c] = MethodCall{m->def, m->self};
        const TypeId fn_type = instance(c, m->def, def_type(m->def), held, expected);
        record(*c.callee, fn_type);
        const Type ft = (*t_)[fn_type]; // a copy: arguments() interns
        if (ft.kind != TypeKind::Fn || ft.params.empty()) {
            return t_->opaque();
        }
        const std::vector<TypeId> params(ft.params.begin() + 1, ft.params.end()); // after self
        const TypeId ret = ft.ret;
        arguments(c, params);
        return ret;
    }

    // A generic's type at this call (keel-generics(7) TYPE ARGUMENTS; KEEL-090, KEEL-027). Its
    // type arguments come, in this order, from `::<...>` (a method's own), the receiver (its
    // impl's), what is expected, and the arguments that mention them. Each must meet its bounds.
    // Recorded for lowering, which makes this instance. Anything not generic is its own type.
    TypeId instance(const ast::CallExpr& c, resolve::DefId def, TypeId generic,
                    std::optional<TypeId> receiver, std::optional<TypeId> expected) {
        if (drop_methods_.contains(def)) {
            report(
                Code::T0001, c.span,
                "`drop` runs by itself when the value is dropped: calling it would drop it twice",
                std::string("let the value go out of scope; std.mem.drop(x) comes with std.mem "
                            "(keel-ownership(7) DROP)"));
        }
        const auto info = generics_.find(def);
        const Type g = (*t_)[generic];
        if (info == generics_.end() || g.kind != TypeKind::Fn) {
            if (!c.type_args.empty() && !lenient(generic)) {
                report(Code::T0001, c.type_args.front()->span,
                       "this function takes no type arguments", std::string("leave out `::<...>`"));
            }
            return generic;
        }
        const Generic gen = info->second; // a copy: inference below may add generics
        std::vector<TypeId> args(gen.bounds.size());
        written_args(c, gen, args);
        const std::size_t first = receiver ? 1 : 0; // a method's self is its receiver
        if (receiver && !g.params.empty()) {
            unify(deref(g.params[0]), deref(*receiver), args);
        }
        if (expected && !lenient(*expected)) {
            unify(g.ret, *expected, args);
        }
        for (std::size_t i = first; i < g.params.size() && i - first < c.args.size(); ++i) {
            if (!bound(g.params[i], args)) { // `e: E` in `ok_or<E>`: E is the argument's type
                unify(g.params[i], infer(*c.args[i - first]), args);
            }
        }
        if (expected && lenient(*expected)) { // what it should be is a mistake reported already
            for (TypeId& a : args) {
                a = a.valid() ? a : t_->error();
            }
        }
        settle_args(c, gen, args, receiver.has_value());
        out_->instances[&c] = args;
        return t_->substitute(generic, args);
    }

    // `::<...>`: the method's own type arguments, or all of a function's (keel-generics(7)).
    void written_args(const ast::CallExpr& c, const Generic& gen, std::vector<TypeId>& args) {
        const std::size_t own = gen.bounds.size() - gen.outer;
        if (c.type_args.empty()) {
            return;
        }
        if (c.type_args.size() != own) {
            report(Code::T0001, c.type_args.front()->span,
                   "`" + gen.name + "` takes " + std::to_string(own) + " type argument" +
                       (own == 1 ? "" : "s") + ", found " + std::to_string(c.type_args.size()),
                   gen.outer > 0 ? std::optional<std::string>(
                                       "its impl's come from the value it is called on")
                                 : std::nullopt);
        }
        for (std::size_t i = 0; i < c.type_args.size() && i < own; ++i) {
            const TypeId a = lower_arg(*c.type_args[i]);
            args[gen.outer + i] =
                argument_kind(a, gen.bounds[gen.outer + i].is_const, c.type_args[i]->span)
                    ? a
                    : t_->error();
        }
    }

    // Every type argument known (T0001 asks for it) and meeting its bounds (T0001 says which).
    void settle_args(const ast::CallExpr& c, const Generic& gen, std::vector<TypeId>& args,
                     bool method) {
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (!args[i].valid() && gen.bounds[i].is_const) { // KEEL-125
                report(Code::T0001, c.span, "a const argument of this call cannot be inferred",
                       std::string(method ? "give the value it is called on a type"
                                          : "write it: `" + gen.name +
                                                "::<4>(...)`, or pass the array it comes "
                                                "from"));
                args[i] = t_->error();
            } else if (!args[i].valid()) {
                report(Code::T0001, c.span, "a type argument of this call cannot be inferred",
                       std::string(method ? "give the argument it comes from a type"
                                          : "write it: `" + gen.name +
                                                "::<...>(...)`, or give the argument it comes "
                                                "from a type"));
                args[i] = t_->error();
            } else if (gen.bounds[i].is_const) {
                // a length, inferred from an array's: nothing to meet
            } else if (const auto miss = unmet(args[i], gen.bounds[i])) {
                report(Code::T0001, c.span, "`" + t_->name(args[i]) + "` is not `" + *miss + "`",
                       "`" + gen.name + "` needs its type argument " + std::to_string(i + 1) +
                           " to be `" + *miss + "` (keel-generics(7) BOUNDS)");
            }
        }
    }

    // What of `b` a `T` with bounds `have` lacks.
    [[nodiscard]] std::optional<std::string> unmet_by(const Bounds& have, const Bounds& b) const {
        if (b.integer && !have.integer) { // first: `Int` brings `Ord`, `Eq` and `Copy`
            return "Int";
        }
        if (b.ord && !have.ord) {
            return "Ord";
        }
        if (b.eq && !have.eq) {
            return "Eq";
        }
        if (b.copy && !have.copy) {
            return "Copy";
        }
        for (const resolve::DefId tr : b.traits) {
            if (std::find(have.traits.begin(), have.traits.end(), tr) == have.traits.end()) {
                return std::string(names_->str(r_->defs[tr].name));
            }
        }
        return std::nullopt;
    }

    // The first of `b` that `t` does not meet, if any (keel-generics(7) BOUNDS).
    std::optional<std::string> unmet(TypeId t, const Bounds& b) {
        if (lenient(t)) {
            return std::nullopt;
        }
        const Type& x = (*t_)[t_->base(t)];
        const auto trait_name = [&](resolve::DefId d) {
            return std::string(names_->str(r_->defs[d].name));
        };
        if (x.kind == TypeKind::Param) { // a generic calling a generic: its own bounds say
            return unmet_by(x.len < bounds_.size() ? bounds_[x.len] : Bounds{}, b);
        }
        if (b.integer && x.kind != TypeKind::Int) { // first: `Int` brings `Ord`, `Eq` and `Copy`
            return "Int"; // a machine integer type: u8 .. u64, i8 .. i64, usize, isize
        }
        std::unordered_set<resolve::DefId> seen;
        const bool std_core = out_->ord_trait.valid();
        if (b.ord && (x.kind != TypeKind::Int || std_core) && !has_impl(out_->ord_trait, t)) {
            return "Ord"; // without std.core (unit tests), the integers are Ord as in KEEL-027
        }
        if (b.eq && !comparable(t, seen) && !has_impl(out_->eq_trait, t)) {
            return "Eq";
        }
        std::unordered_set<resolve::DefId> seen_copy;
        if (b.copy && !copyable(t, seen_copy)) {
            return "Copy";
        }
        for (const resolve::DefId tr : b.traits) {
            if (tr != out_->eq_trait && tr != out_->ord_trait && !has_impl(tr, t)) {
                return trait_name(tr);
            }
        }
        return std::nullopt;
    }
    // std.alloc's Alloc, if the program has it.
    [[nodiscard]] resolve::DefId alloc_trait() const {
        for (const auto& [def, tr] : out_->traits) {
            if (r_->modules[r_->defs[def].module] == "std.alloc" &&
                names_->str(tr->name.name) == "Alloc") {
                return def;
            }
        }
        return {};
    }

    // `[x; n]` copies x (keel-types(7) COPY AND MOVE): a `T` must be Copy, and nothing in x may
    // need dropping. (A reference in an array is O0005's, the ownership pass's.)
    void repeat_copies(const ast::Expr& value, TypeId t) {
        if (lenient(t)) {
            return;
        }
        const Type& x = (*t_)[t_->base(t)];
        std::unordered_set<resolve::DefId> seen;
        const bool param = x.kind == TypeKind::Param;
        if ((param && !copyable(t, seen)) || (!param && holds_drop(t, seen))) {
            report(Code::T0001, value.span,
                   "`[x; n]` copies x, and `" + t_->name(t) + "` is not Copy" +
                       (param ? std::string() : ": it needs dropping"),
                   std::string(param ? "bound it `Copy`" : "build the array element by element"));
        }
    }

    // Does a value of t need dropping: is there an `impl Drop` in it (keel-ownership(7) DROP)?
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    bool holds_drop(TypeId t, std::unordered_set<resolve::DefId>& seen) {
        const Type x = (*t_)[t_->base(t)]; // a copy: substitute interns
        if (x.kind == TypeKind::Array) {
            return holds_drop(x.params[0], seen);
        }
        if (x.kind != TypeKind::Adt) {
            return false;
        }
        if (has_impl(out_->drop_trait, t_->base(t))) {
            return true;
        }
        const auto a = adts_.find(x.def);
        if (a != adts_.end() && a->second.builtin != hir::Builtin::None) {
            return true;
        }
        if (a == adts_.end() || !seen.insert(x.def).second) {
            return false;
        }
        const hir::Adt adt = a->second;
        for (const hir::AdtField& f : adt.fields) {
            if (holds_drop(t_->substitute(f.type, x.params), seen)) {
                return true;
            }
        }
        for (const hir::AdtVariant& v : adt.variants) {
            for (const TypeId p : v.payload) {
                if (holds_drop(t_->substitute(p, x.params), seen)) {
                    return true;
                }
            }
        }
        return false;
    }

    [[nodiscard]] bool has_impl(resolve::DefId trait, TypeId t) const {
        return trait.valid() && out_->impl_of(trait, t) != nullptr;
    }

    // keel-types(7) COPY AND MOVE: every part plain data, no `&mut`. As own::is_copy, which the
    // ownership pass uses on each instance.
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    bool copyable(TypeId t, std::unordered_set<resolve::DefId>& seen) {
        const Type x = (*t_)[t]; // a copy: substitute interns
        switch (x.kind) {
        case TypeKind::Param:
            return x.len < bounds_.size() && bounds_[x.len].copy;
        case TypeKind::Ref:
            return !x.is_mut;
        case TypeKind::Ptr:
            return true; // a plain address (keel-trusted(7))
        case TypeKind::Array:
        case TypeKind::Slice:
        case TypeKind::Refined:
            return copyable(x.params[0], seen);
        case TypeKind::Adt: {
            if (has_impl(out_->drop_trait, t)) {
                return false; // a copy would be dropped twice (keel-ownership(7) DROP)
            }
            const auto a = adts_.find(x.def);
            if (a != adts_.end() && a->second.builtin != hir::Builtin::None) {
                return false; // a Vec or a Box owns memory (std.vec(3), std.box(3))
            }
            if (a == adts_.end() || !seen.insert(x.def).second) {
                return true;
            }
            const hir::Adt adt = a->second;
            for (const hir::AdtField& f : adt.fields) {
                if (!copyable(t_->substitute(f.type, x.params), seen)) {
                    return false;
                }
            }
            for (const hir::AdtVariant& v : adt.variants) {
                for (const TypeId p : v.payload) {
                    if (!copyable(t_->substitute(p, x.params), seen)) {
                        return false;
                    }
                }
            }
            return true;
        }
        case TypeKind::Error:
        case TypeKind::Opaque:
        case TypeKind::Unit:
        case TypeKind::Never:
        case TypeKind::Bool:
        case TypeKind::Str:
        case TypeKind::Int:
        case TypeKind::MathInt:
        case TypeKind::Fn:
        case TypeKind::Range:
        case TypeKind::Seq:
        case TypeKind::Set:
        case TypeKind::Map:
        case TypeKind::Const:
            return true;
        }
        return true;
    }

    // How many type parameters a generic's type mentions (the highest index, plus one).
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] std::size_t param_count(TypeId t) const {
        const Type& x = (*t_)[t];
        std::size_t n = x.kind == TypeKind::Param ? x.len + 1 : 0;
        for (const TypeId p : x.params) {
            n = std::max(n, param_count(p));
        }
        return x.ret.valid() ? std::max(n, param_count(x.ret)) : n;
    }
    // NOLINTNEXTLINE(misc-no-recursion)
    [[nodiscard]] bool bound(TypeId t, const std::vector<TypeId>& args) const {
        const Type& x = (*t_)[t];
        if (x.kind == TypeKind::Param) {
            return x.len < args.size() && args[x.len].valid();
        }
        return std::all_of(x.params.begin(), x.params.end(),
                           [&](TypeId p) { return bound(p, args); }) &&
               (!x.ret.valid() || bound(x.ret, args));
    }
    // Binds the parameters `pattern` mentions to the matching parts of `concrete`; a part that
    // does not match binds nothing, and the check after substitution reports it.
    // NOLINTNEXTLINE(misc-no-recursion)
    void unify(TypeId pattern, TypeId concrete, std::vector<TypeId>& args) const {
        const Type& p = (*t_)[pattern];
        const Type& k = (*t_)[t_->strip_refinements(concrete)];
        if (p.kind == TypeKind::Param) {
            if (p.len < args.size() && !args[p.len].valid()) {
                args[p.len] = t_->strip_refinements(concrete);
            }
            return;
        }
        if (p.kind == TypeKind::Slice && k.kind == TypeKind::Array && !p.params.empty() &&
            !k.params.empty()) { // `&mut a` for `&mut [T]`: an array's elements (BUG-0050)
            unify(p.params[0], k.params[0], args);
            return;
        }
        if (p.kind != k.kind || p.params.size() != k.params.size() || p.def != k.def) {
            return;
        }
        for (std::size_t i = 0; i < p.params.size(); ++i) {
            unify(p.params[i], k.params[i], args);
        }
    }

    // ---- The operations of seq, set and map (std.spec(3), KEEL-096)

    // `seq.empty()`, `seq.of(a)`, `set.empty()`, `map.empty()`: an empty one takes its type from
    // the expected type.
    std::optional<TypeId> spec_constructor(const ast::CallExpr& c, std::optional<TypeId> expected) {
        if (c.callee->kind != ExprKind::Field) {
            return std::nullopt;
        }
        const auto& f = as<ast::FieldExpr>(*c.callee);
        const resolve::Use* use = f.base->kind == ExprKind::Name ? r_->use_of(f.base) : nullptr;
        if (use == nullptr || !use->def.valid() ||
            r_->defs[use->def].kind != DefKind::BuiltinType) {
            return std::nullopt;
        }
        const std::string_view type = names_->str(r_->defs[use->def].name);
        const std::string_view member = names_->str(f.field.name);
        const TypeKind want = collection_kind(type);
        if (want == TypeKind::Error) {
            return std::nullopt;
        }
        record(*f.base, t_->opaque()); // the type itself is not a value
        if (member == "of" && want == TypeKind::Seq) {
            return seq_of(c);
        }
        if (member != "empty") {
            report(Code::T0004, f.field.span,
                   "`" + std::string(type) + "` has no function `" + std::string(member) + "`",
                   std::string(type == "seq" ? "`seq.empty()` or `seq.of(a)`"
                                             : "`" + std::string(type) + ".empty()`"));
            return t_->error();
        }
        return empty(c, type, want, expected);
    }

    // `seq.of(a)`: the elements of an array or slice.
    TypeId seq_of(const ast::CallExpr& c) {
        if (!arity(c, 1)) {
            return t_->error();
        }
        const TypeId a = infer(*c.args[0]);
        const auto elem = element(a); // a str's: its bytes (KEEL-093)
        if (!elem) {
            if (!lenient(a)) {
                report(Code::T0001, c.args[0]->span,
                       "`seq.of` takes an array, a slice or a str, found `" + t_->name(a) + "`");
            }
            return t_->error();
        }
        out_->spec_ops[&c] = hir::SpecOp::SeqOf;
        return t_->seq(*elem);
    }

    // `seq.empty()`, `set.empty()`, `map.empty()`: of the expected type.
    TypeId empty(const ast::CallExpr& c, std::string_view type, TypeKind want,
                 std::optional<TypeId> expected) {
        if (!arity(c, 0)) {
            return t_->error();
        }
        if (!expected || (*t_)[*expected].kind != want) {
            report(Code::T0001, c.span,
                   "the element type of `" + std::string(type) + ".empty()` is unknown here",
                   "give it a type: `let s: " +
                       std::string(type == "map" ? "map<u8, u8>" : std::string(type) + "<u8>") +
                       " = " + std::string(type) + ".empty()`");
            return t_->error();
        }
        out_->spec_ops[&c] = empty_op(want);
        return *expected;
    }

    [[nodiscard]] static TypeKind collection_kind(std::string_view type) {
        if (type == "seq") {
            return TypeKind::Seq;
        }
        if (type == "set") {
            return TypeKind::Set;
        }
        return type == "map" ? TypeKind::Map : TypeKind::Error;
    }
    [[nodiscard]] static hir::SpecOp empty_op(TypeKind want) {
        if (want == TypeKind::Seq) {
            return hir::SpecOp::SeqEmpty;
        }
        return want == TypeKind::Set ? hir::SpecOp::SetEmpty : hir::SpecOp::MapEmpty;
    }

    bool arity(const ast::CallExpr& c, std::size_t want) {
        if (c.args.size() == want) {
            return true;
        }
        for (const ast::Expr* a : c.args) {
            (void)infer(*a);
        }
        report(Code::T0002, c.span,
               "expected " + std::to_string(want) + " argument" + (want == 1 ? "" : "s") +
                   ", found " + std::to_string(c.args.size()));
        return false;
    }

    // `s.push(v)`, `s.update(i, v)`, `s.contains(x)`, `m.keys()`, ...: the method of a seq, set
    // or map value, with its operands checked against its element types.
    std::optional<TypeId> spec_method(const ast::CallExpr& c, const ast::FieldExpr& f,
                                      TypeId held) {
        const Type h = (*t_)[held];
        if (h.kind != TypeKind::Seq && h.kind != TypeKind::Set && h.kind != TypeKind::Map) {
            return std::nullopt;
        }
        const std::string_view m = names_->str(f.field.name);
        struct Op {
            TypeKind on;
            std::string_view name;
            hir::SpecOp op;
        };
        static constexpr std::array<Op, 10> kOps{{
            {TypeKind::Seq, "update", hir::SpecOp::SeqUpdate},
            {TypeKind::Seq, "push", hir::SpecOp::SeqPush},
            {TypeKind::Set, "contains", hir::SpecOp::SetContains},
            {TypeKind::Set, "insert", hir::SpecOp::SetInsert},
            {TypeKind::Set, "remove", hir::SpecOp::SetRemove},
            {TypeKind::Set, "subset", hir::SpecOp::SetSubset},
            {TypeKind::Map, "contains", hir::SpecOp::MapContains},
            {TypeKind::Map, "insert", hir::SpecOp::MapInsert},
            {TypeKind::Map, "remove", hir::SpecOp::MapRemove},
            {TypeKind::Map, "keys", hir::SpecOp::MapKeys},
        }};
        const auto* const op = std::find_if(
            kOps.begin(), kOps.end(), [&](const Op& o) { return o.on == h.kind && o.name == m; });
        if (op == kOps.end()) {
            for (const ast::Expr* a : c.args) {
                (void)infer(*a);
            }
            report(Code::T0004, f.field.span,
                   "`" + t_->name(held) + "` has no method `" + std::string(m) + "`",
                   std::string("see std.spec(3) for what it has"));
            return t_->error();
        }
        const TypeId boolean = t_->boolean();
        const TypeId math_int = t_->math(false);
        std::vector<TypeId> params;
        TypeId ret = held;
        switch (op->op) {
        case hir::SpecOp::SeqUpdate:
            params = {math_int, h.params[0]};
            break;
        case hir::SpecOp::SeqPush:
        case hir::SpecOp::SetInsert:
        case hir::SpecOp::SetRemove:
        case hir::SpecOp::MapRemove:
            params = {h.params[0]};
            break;
        case hir::SpecOp::SetContains:
        case hir::SpecOp::MapContains:
            params = {h.params[0]};
            ret = boolean;
            break;
        case hir::SpecOp::SetSubset:
            params = {held};
            ret = boolean;
            break;
        case hir::SpecOp::MapInsert:
            params = {h.params[0], h.params[1]};
            break;
        case hir::SpecOp::MapKeys:
            ret = t_->set(h.params[0]);
            break;
        case hir::SpecOp::SeqConcat:
        case hir::SpecOp::SeqEmpty:
        case hir::SpecOp::SeqOf:
        case hir::SpecOp::SetEmpty:
        case hir::SpecOp::MapEmpty:
            break;
        }
        if (!arity(c, params.size())) {
            return t_->error();
        }
        for (std::size_t i = 0; i < params.size(); ++i) {
            (void)check(*c.args[i], params[i]);
        }
        out_->spec_ops[&c] = op->op;
        return ret;
    }

    // `x.m(...)` may call a method unless x is std.io, a type (`Ring.new`, `u32.MAX`) or the
    // field names a variant (`Shape.Circle(r)`).
    // `geom.area`: the resolver recorded the item itself (a variant is variant_target's).
    [[nodiscard]] bool module_item(const ast::FieldExpr& f) const {
        const resolve::Use* u = r_->use_of(&f);
        return u != nullptr && u->def.valid() && r_->defs[u->def].kind != DefKind::Variant;
    }

    // What a base names, if it is a name: `Ring` in `Ring.new`, or `geom.Ring` (KEEL-025).
    [[nodiscard]] const resolve::Use* type_use(const ast::Expr& base) const {
        if (base.kind == ExprKind::Name) {
            return r_->use_of(&base);
        }
        if (base.kind == ExprKind::Field && module_item(as<ast::FieldExpr>(base))) {
            return r_->use_of(&base);
        }
        return nullptr;
    }

    // N0003: a field, method or associated function of another module's type that is not `pub`
    // (keel-modules(7)).
    void visible(resolve::DefId member, Span at, std::string_view what) {
        if (!member.valid() || !item_.valid()) {
            return;
        }
        const resolve::Def& d = r_->defs[member];
        const std::uint32_t home = r_->defs[item_].module;
        if (d.is_pub || d.module == home || trait_methods_.contains(member)) {
            return; // an impl's method of a trait is as visible as the trait (KEEL-028)
        }
        const std::string& mod = r_->modules[d.module];
        Diagnostic diag(Code::N0003, at,
                        "`" + std::string(names_->str(d.name)) + "` is a private " +
                            std::string(what) + " of module `" + mod + "`");
        diag.with_label(d.span, "defined here, without `pub`");
        diag.with_help("mark it `pub` in `" + mod + "`, or use something that is");
        diags_->report(std::move(diag));
    }

    [[nodiscard]] bool may_be_method(const ast::FieldExpr& f) const {
        if (is_std_io(*f.base, *r_, *names_) || variant_target(f) || module_item(f)) {
            return false;
        }
        const resolve::Use* use = type_use(*f.base); // null unless the base is a name
        if (use == nullptr || !use->def.valid()) {
            return true;
        }
        const DefKind k = r_->defs[use->def].kind;
        return k != DefKind::Struct && k != DefKind::Enum && k != DefKind::BuiltinType;
    }

    // `a.cmp(&b)` on a `T`: a method of one of its bounds' traits (keel-generics(7) TRAITS), with
    // the trait's signature for `T`. Lowering calls the instance's impl of it.
    std::optional<TypeId> param_method(const ast::CallExpr& c, const ast::FieldExpr& f,
                                       TypeId receiver, TypeId held) {
        const std::size_t i = (*t_)[held].len;
        const ast::FnItem* found = nullptr;
        if (i < bounds_.size()) {
            for (const resolve::DefId tr : bounds_[i].traits) {
                const auto it = out_->traits.find(tr);
                if (it == out_->traits.end()) {
                    continue;
                }
                for (const ast::Item* member : it->second->items) {
                    if (member->kind == ast::ItemKind::Fn &&
                        as<ast::FnItem>(*member).name.name == f.field.name) {
                        found = &as<ast::FnItem>(*member);
                    }
                }
            }
        }
        if (found == nullptr) {
            for (const ast::Expr* a : c.args) {
                (void)infer(*a);
            }
            report(Code::T0004, f.field.span,
                   "`" + t_->name(held) + "` has no method `" +
                       std::string(names_->str(f.field.name)) + "`",
                   std::string("a bound gives a type parameter its trait's methods, as `T: Ord` "
                               "gives `cmp`"));
            return t_->error();
        }
        const resolve::DefId def = r_->decl_of(found);
        ast::SelfKind kind = ast::SelfKind::None;
        for (const ast::Param& p : found->params) {
            if (p.self_kind != ast::SelfKind::None) {
                kind = p.self_kind;
            }
        }
        if (kind == ast::SelfKind::RefMut) {
            mutable_receiver(f, Method{found->name.name, def, kind}, receiver);
        }
        out_->methods[&c] = MethodCall{def, kind};
        const TypeId fn_type = t_->substitute(def_type(def), {held});
        record(*c.callee, fn_type);
        const Type ft = (*t_)[fn_type];
        if (ft.kind != TypeKind::Fn || ft.params.empty()) {
            return t_->opaque();
        }
        const std::vector<TypeId> params(ft.params.begin() + 1, ft.params.end());
        const TypeId ret = ft.ret;
        arguments(c, params);
        return ret;
    }

    // T0001, T0003 or T0004 for a call of something that is not a method of `held`.
    void no_method(const ast::FieldExpr& f, TypeId held, bool without_self) {
        if ((*t_)[t_->base(held)].kind != TypeKind::Adt) { // an integer's or bool's (std's impls)
            report(Code::T0004, f.field.span,
                   "`" + t_->name(held) + "` has no method `" +
                       std::string(names_->str(f.field.name)) + "`");
            return;
        }
        const resolve::DefId def = (*t_)[held].def;
        const std::string member(names_->str(f.field.name));
        const std::vector<hir::AdtField>& fields = adts_.at(def).fields;
        const bool is_field =
            std::any_of(fields.begin(), fields.end(),
                        [&](const hir::AdtField& x) { return x.name == f.field.name; });
        if (without_self) {
            report(Code::T0001, f.field.span,
                   "`" + member + "` takes no `self`: call it on the type, `" + t_->name(held) +
                       "." + member + "(...)`");
        } else if (is_field) {
            report(Code::T0003, f.field.span,
                   "`" + member + "` is a field, not a method, so it cannot be called");
        } else {
            report(Code::T0004, f.field.span,
                   "`" + t_->name(held) + "` has no method `" + member + "`",
                   closest_member(def, f.field.name, false));
        }
    }

    // A `&mut self` method needs a receiver that may change (T0006 otherwise).
    void mutable_receiver(const ast::FieldExpr& f, const Method& m, TypeId receiver) {
        const Type& rt = (*t_)[receiver];
        if (rt.is_mut) {
            return;
        }
        const bool through_ref = rt.kind == TypeKind::Ref;
        const std::optional<std::string> why =
            through_ref ? std::optional<std::string>("what a `&` reference points at, which "
                                                     "cannot change")
                        : immutable(*f.base);
        if (!why) {
            return;
        }
        report(Code::T0006, f.base->span,
               "cannot call `" + std::string(names_->str(m.name)) +
                   "`, which takes `&mut self`, on " + *why,
               through_ref ? std::optional<std::string>("take a `&mut` reference instead of a `&`")
                           : mutable_help(*f.base));
    }

    void arguments(const ast::CallExpr& c, const std::vector<TypeId>& params) {
        if (params.size() != c.args.size()) {
            report(Code::T0002, c.callee->span,
                   "expected " + std::to_string(params.size()) + " argument" +
                       (params.size() == 1 ? "" : "s") + ", found " +
                       std::to_string(c.args.size()));
        }
        for (std::size_t i = 0; i < c.args.size(); ++i) {
            if (i < params.size()) {
                (void)check(*c.args[i], params[i]);
            } else {
                (void)infer(*c.args[i]);
            }
        }
    }

    // Why the place `e` may not change, or nothing if it may: a `var`, or reached through `&mut`
    // (keel-types(7) STRUCTS; keel-errors(7) T0006). A value that is not a place (a call's
    // result) is a fresh temporary, which may.
    std::optional<std::string> immutable(const ast::Expr& e) {
        if (e.kind == ExprKind::Paren) {
            return immutable(*as<ast::ParenExpr>(e).inner);
        }
        if (e.kind == ExprKind::SelfValue) {
            return std::string("`self`, which is taken by value");
        }
        if (e.kind == ExprKind::Name) {
            return immutable_name(e);
        }
        if (e.kind == ExprKind::Field || e.kind == ExprKind::Index) {
            const ast::Expr& base = e.kind == ExprKind::Field ? *as<ast::FieldExpr>(e).base
                                                              : *as<ast::IndexExpr>(e).base;
            if (const auto by_ref = through(base)) {
                return *by_ref;
            }
            return immutable(base);
        }
        if (e.kind == ExprKind::Unary) {
            const auto& u = as<ast::UnaryExpr>(e);
            if (u.op != ast::UnOp::Deref) {
                return std::string("a value that is not a place");
            }
            const auto by_ref = through(*u.operand);
            return by_ref ? *by_ref : std::nullopt;
        }
        return std::nullopt; // a temporary: a call's result, a literal
    }

    // A place reached through `base`, when base's type decides it: nothing when it does not (a
    // struct or array: the place is as mutable as base), nullopt inside when it may change.
    std::optional<std::optional<std::string>> through(const ast::Expr& base) {
        const auto bt = out_->exprs.find(&base);
        if (bt == out_->exprs.end() || lenient(bt->second)) {
            return std::optional<std::string>(); // may: nothing more to say
        }
        const Type& t = (*t_)[bt->second];
        if (t.kind == TypeKind::Ref) {
            if (t.is_mut) {
                return std::optional<std::string>();
            }
            return std::optional<std::string>(
                "what a `&` reference points at, which cannot change");
        }
        if (t.kind == TypeKind::Str) {
            return std::optional<std::string>("a `str`, which cannot change");
        }
        if (t.kind == TypeKind::Ptr) {
            return t.is_mut ? std::optional<std::string>()
                            : std::optional<std::string>(
                                  "what a `*T` points at: writing needs a `*mut T`");
        }
        return std::nullopt;
    }

    std::optional<std::string> immutable_name(const ast::Expr& e) {
        const resolve::Use* use = r_->use_of(&e);
        if (use == nullptr || !use->def.valid()) {
            return std::nullopt;
        }
        const resolve::Def& d = r_->defs[use->def];
        const std::string name(names_->str(d.name));
        if (d.kind == DefKind::Local) {
            if (d.is_mut) {
                return std::nullopt;
            }
            return "`" + name + "`: it is a `let`";
        }
        if (d.kind == DefKind::Param) {
            return "the parameter `" + name + "`";
        }
        if (d.kind == DefKind::SelfParam) {
            return std::string("`self`, which is taken by value");
        }
        return "`" + name + "`: it is a " + std::string(resolve::kind_name(d.kind));
    }
    std::optional<std::string> mutable_help(const ast::Expr& e) {
        if (const auto why = immutable(e); why && why->find("`&` reference") != std::string::npos) {
            return std::string("take a `&mut` reference instead of a `&`");
        }
        const ast::Expr* root = &e;
        while (root->kind == ExprKind::Field || root->kind == ExprKind::Index ||
               root->kind == ExprKind::Paren) {
            if (root->kind == ExprKind::Field) {
                root = as<ast::FieldExpr>(*root).base;
            } else if (root->kind == ExprKind::Index) {
                root = as<ast::IndexExpr>(*root).base;
            } else {
                root = as<ast::ParenExpr>(*root).inner;
            }
        }
        if (root->kind == ExprKind::Name) {
            const resolve::Use* use = r_->use_of(root);
            if (use != nullptr && use->def.valid()) {
                const resolve::Def& d = r_->defs[use->def];
                const std::string name(names_->str(d.name));
                if (d.kind == DefKind::Local && !d.is_mut) {
                    return "declare it with `var " + name + "`";
                }
                if (d.kind == DefKind::Param) {
                    return "copy it first: `var " + name + "2 = " + name + "`";
                }
            }
        }
        return std::nullopt;
    }

    // ---- Enums: variants and their constructors (KEEL-026; keel-types(7) ENUMS)

    // The variant `e` names directly: `None`, `Some`, `Shape.Circle`, or the callee of a call of
    // one. Nothing for a bare variant the resolver left to the checker (bare_variant).
    [[nodiscard]] std::optional<resolve::DefId> variant_target(const ast::Expr& e) const {
        const ast::Expr* x = e.kind == ExprKind::Call ? as<ast::CallExpr>(e).callee : &e;
        if (x->kind != ExprKind::Name && x->kind != ExprKind::Field) {
            return std::nullopt;
        }
        const resolve::Use* use = r_->use_of(x);
        if (use == nullptr || !use->def.valid() || use->deferred ||
            r_->defs[use->def].kind != DefKind::Variant) {
            return std::nullopt;
        }
        return use->def;
    }
    // A bare name the resolver deferred: a variant of the enum the context expects.
    [[nodiscard]] const ast::Expr* bare_variant(const ast::Expr& e) const {
        const ast::Expr* x = e.kind == ExprKind::Call ? as<ast::CallExpr>(e).callee : &e;
        if (x->kind != ExprKind::Name) {
            return nullptr;
        }
        const resolve::Use* use = r_->use_of(x);
        return use != nullptr && use->deferred ? x : nullptr;
    }

    // The variant named `name` of the enum `t` (references stripped), with its index.
    [[nodiscard]] std::optional<std::pair<resolve::DefId, std::size_t>>
    variant_named(TypeId t, Symbol name) const {
        const Type& x = (*t_)[deref(t)];
        if (x.kind != TypeKind::Adt || !adts_.contains(x.def) || !adts_.at(x.def).is_enum) {
            return std::nullopt;
        }
        const hir::Adt& a = adts_.at(x.def);
        for (std::size_t i = 0; i < a.variants.size(); ++i) {
            if (a.variants[i].name == name) {
                return std::pair{a.variants[i].def, i};
            }
        }
        return std::nullopt;
    }

    // N0001 for a bare variant with no enum to take it from, naming the enums that have it.
    void unknown_variant(const ast::Expr& name_expr, std::optional<TypeId> expected) {
        const Symbol name = as<ast::NameExpr>(name_expr).name;
        std::vector<std::string> owners;
        for (const auto& [def, a] : adts_) {
            for (const hir::AdtVariant& v : a.variants) {
                if (v.name == name) {
                    owners.emplace_back(names_->str(a.name));
                }
            }
        }
        std::sort(owners.begin(), owners.end());
        const std::string n(names_->str(name));
        std::string help =
            owners.empty() ? std::string("check the name") : "write `" + owners[0] + "." + n + "`";
        if (!owners.empty()) {
            help += expected ? ", or expect a `" + owners[0] + "` here" : "";
        }
        report(Code::N0001, name_expr.span,
               "unknown name `" + n + "`" +
                   (expected && !lenient(*expected)
                        ? ": `" + t_->name(*expected) + "` has no variant `" + n + "`"
                        : ""),
               help);
    }

    // A variant as a value: `None`, `Shape.Empty`, or a constructor call `Some(x)`, `Circle(r)`.
    TypeId variant(const ast::Expr& e, std::optional<TypeId> expected) {
        const bool called = e.kind == ExprKind::Call;
        const ast::Expr& head = called ? *as<ast::CallExpr>(e).callee : e;
        const std::span<const ast::Expr* const> args =
            called ? as<ast::CallExpr>(e).args : std::span<const ast::Expr* const>();
        const std::optional<resolve::DefId> def = which_variant(e, expected);
        const auto infer_args = [&] {
            for (const ast::Expr* a : args) {
                (void)infer(*a);
            }
        };
        if (!def) {
            infer_args();
            return t_->error();
        }
        const hir::AdtVariant* v = variant_info(*def);
        if (v == nullptr) {
            infer_args();
            return t_->opaque();
        }
        out_->targets[&head] = *def;
        const resolve::DefId enum_def = r_->defs[*def].parent;
        const hir::Adt& a = adts_.at(enum_def);
        const std::string ename(names_->str(a.name));
        const std::vector<TypeId> payload = v->payload; // copies: interning may grow the tables
        const std::string vname(names_->str(v->name));
        if (!variant_shape(e, head, called, args, payload, vname)) {
            return t_->error();
        }
        // The type's arguments: from the expected type if it is this enum, else from the payload.
        std::vector<TypeId> type_args(a.generics);
        if (expected && (*t_)[*expected].kind == TypeKind::Adt &&
            (*t_)[*expected].def == enum_def) {
            type_args = (*t_)[*expected].params;
        }
        const bool failed = !payload_values(args, payload, type_args);
        if (!known_arguments(e, type_args, a, vname, payload.empty())) {
            return t_->error();
        }
        return failed ? t_->error() : bounded(enum_def, ename, type_args, e.span);
    }

    // The variant `e` names: directly, or a bare name decided by the expected type (N0001 when
    // there is none to take it from).
    std::optional<resolve::DefId> which_variant(const ast::Expr& e,
                                                std::optional<TypeId> expected) {
        if (const std::optional<resolve::DefId> def = variant_target(e)) {
            return def;
        }
        const ast::Expr* bare = bare_variant(e);
        const auto found = bare != nullptr && expected
                               ? variant_named(*expected, as<ast::NameExpr>(*bare).name)
                               : std::nullopt;
        if (found) {
            return found->first;
        }
        if (bare != nullptr && !(expected && lenient(*expected))) {
            unknown_variant(*bare, expected);
        }
        return std::nullopt;
    }

    [[nodiscard]] const hir::AdtVariant* variant_info(resolve::DefId def) const {
        const auto a = adts_.find(r_->defs[def].parent);
        if (a == adts_.end()) {
            return nullptr;
        }
        for (const hir::AdtVariant& x : a->second.variants) {
            if (x.def == def) {
                return &x;
            }
        }
        return nullptr;
    }

    // Called with values exactly when the variant has a payload, and with as many: else reports.
    bool variant_shape(const ast::Expr& e, const ast::Expr& head, bool called,
                       std::span<const ast::Expr* const> args, const std::vector<TypeId>& payload,
                       const std::string& vname) {
        if (!called && !payload.empty()) {
            report(Code::T0001, e.span,
                   "`" + vname + "` needs its payload: `" + vname + "(" +
                       std::string(payload.size() == 1 ? "x" : "x, y") + ")`");
            return false;
        }
        if (called && payload.empty()) {
            for (const ast::Expr* x : args) {
                (void)infer(*x);
            }
            report(Code::T0003, head.span,
                   "`" + vname + "` has no payload, so it is not called: write `" + vname + "`");
            return false;
        }
        if (args.size() != payload.size() && called) {
            report(Code::T0002, head.span,
                   "`" + vname + "` takes " + std::to_string(payload.size()) + " value" +
                       (payload.size() == 1 ? "" : "s") + ", found " + std::to_string(args.size()));
        }
        return true;
    }

    // Checks each value against its payload type, filling in the type arguments it decides
    // (`Some(7u8)`: T is u8). False if one did not fit.
    bool payload_values(std::span<const ast::Expr* const> args, const std::vector<TypeId>& payload,
                        std::vector<TypeId>& type_args) {
        bool ok = true;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (i >= payload.size()) {
                (void)infer(*args[i]);
                continue;
            }
            const Type p = (*t_)[payload[i]]; // a copy: infer() below may move the table
            if (p.kind == TypeKind::Param && !type_args[p.len].valid()) {
                type_args[p.len] = infer(*args[i]);
                ok = ok && (*t_)[type_args[p.len]].kind != TypeKind::Error;
                continue;
            }
            const TypeId want = t_->substitute(payload[i], type_args);
            ok = (*t_)[check(*args[i], want)].kind != TypeKind::Error && ok;
        }
        return ok;
    }

    // Every type argument known; else T0001 asks for the type (`None` with nothing expected).
    bool known_arguments(const ast::Expr& e, const std::vector<TypeId>& type_args,
                         const hir::Adt& a, const std::string& vname, bool no_payload) {
        if (std::all_of(type_args.begin(), type_args.end(), [](TypeId t) { return t.valid(); })) {
            return true;
        }
        const std::string ename(names_->str(a.name));
        std::string message = "the type of `" + vname + "` is unknown here: `";
        message += ename + "` needs its type argument";
        message += a.generics == 1 ? "" : "s";
        std::string help = "write the type, as in `let x: " + ename;
        help += ename == "Result" ? "<u32, Error>" : "<u32>";
        help += " = " + vname + (no_payload ? "" : "(...)") + "`";
        report(Code::T0001, e.span, std::move(message), std::move(help));
        return false;
    }

    // ---- Struct literals (keel-types(7) STRUCTS)

    TypeId struct_literal(const ast::StructLitExpr& e, std::optional<TypeId> expected) {
        const resolve::Use* use = r_->use_of(&e);
        const auto infer_all = [&] {
            for (const ast::FieldInit& f : e.fields) {
                (void)infer(*f.value);
            }
        };
        if (use == nullptr || !use->def.valid()) {
            infer_all();
            return t_->error(); // N0001 or N0002 was reported
        }
        const resolve::Def& d = r_->defs[use->def];
        if (d.kind != DefKind::Struct || !adts_.contains(use->def)) {
            infer_all();
            report(Code::T0001, use->span,
                   "`" + std::string(names_->str(d.name)) + "` is a " +
                       std::string(resolve::kind_name(d.kind)) +
                       ", not a struct: `{ field: value }` builds a struct");
            return t_->error();
        }
        hir::Adt a = adts_.at(use->def);      // a copy: checking may intern types
        if (a.builtin == hir::Builtin::Reg) { // std.mmio(3): only a device has registers
            infer_all();
            report(Code::T0001, use->span, "a `Reg` is a device's, not made by a program",
                   std::string("get its register block with `mmio.at(address)` (std.mmio(3))"));
            return t_->error();
        }
        if (a.builtin != hir::Builtin::None) {
            infer_all();
            report(Code::T0001, use->span,
                   "`" + std::string(names_->str(d.name)) + "` is built by its functions (`" +
                       std::string(names_->str(d.name)) + ".new`), not by a literal");
            return t_->error();
        }
        const std::vector<TypeId> args = literal_args(a, e, expected, use->span);
        std::vector<bool> given(a.fields.size(), false);
        bool failed = false;
        for (const ast::FieldInit& f : e.fields) {
            failed = !field_init(a, f, given) || failed;
        }
        std::string missing;
        for (std::size_t i = 0; i < a.fields.size(); ++i) {
            if (!given[i]) {
                missing += (missing.empty() ? "`" : ", `") +
                           std::string(names_->str(a.fields[i].name)) + "`";
            }
        }
        if (!missing.empty() && !failed) {
            report(Code::T0004, use->span,
                   "`" + std::string(names_->str(a.name)) + " { ... }` leaves out " + missing,
                   std::string("give every field a value"));
            failed = true;
        }
        return failed ? t_->error()
                      : bounded(a.def, std::string(names_->str(a.name)), args, use->span);
    }

    // A generic struct literal's type arguments (KEEL-027): from what is expected, else from the
    // fields' values. Puts them into `a`'s field types.
    std::vector<TypeId> literal_args(hir::Adt& a, const ast::StructLitExpr& e,
                                     std::optional<TypeId> expected, Span at) {
        std::vector<TypeId> args(a.generics);
        if (a.generics == 0) {
            return args;
        }
        if (expected && (*t_)[*expected].kind == TypeKind::Error) { // its mistake was reported
            for (TypeId& t : args) {
                t = t_->error();
            }
            for (hir::AdtField& fld : a.fields) {
                fld.type = t_->error();
            }
            return args;
        }
        if (expected && (*t_)[*expected].kind == TypeKind::Adt && (*t_)[*expected].def == a.def) {
            args = (*t_)[*expected].params;
        }
        for (const ast::FieldInit& f : e.fields) {
            for (const hir::AdtField& fld : a.fields) {
                if (fld.name == f.name.name && !bound(fld.type, args)) {
                    unify(fld.type, infer(*f.value), args);
                }
            }
        }
        for (TypeId& t : args) {
            if (!t.valid()) {
                report(Code::T0001, at,
                       "the type arguments of `" + std::string(names_->str(a.name)) +
                           "` cannot be inferred here",
                       std::string("give the literal a type: `let p: ") +
                           std::string(names_->str(a.name)) + "<...> = ...`");
                t = t_->error();
            }
        }
        for (hir::AdtField& fld : a.fields) {
            fld.type = t_->substitute(fld.type, args);
        }
        return args;
    }

    // One `name: value` of a struct literal: a field given once, its value of the field's type.
    bool field_init(const hir::Adt& a, const ast::FieldInit& f, std::vector<bool>& given) {
        std::optional<std::size_t> at;
        for (std::size_t i = 0; i < a.fields.size(); ++i) {
            if (a.fields[i].name == f.name.name) {
                at = i;
            }
        }
        if (at) {
            visible(a.fields[*at].def, f.name.span, "field");
        }
        if (!at || given[*at]) {
            (void)infer(*f.value);
            const std::string n(names_->str(f.name.name));
            if (!at) {
                report(Code::T0004, f.name.span,
                       "`" + std::string(names_->str(a.name)) + "` has no field `" + n + "`",
                       closest_member(a.def, f.name.name, true));
            } else {
                report(Code::T0004, f.name.span, "`" + n + "` is given twice",
                       std::string("give each field once"));
            }
            return false;
        }
        given[*at] = true;
        return (*t_)[check(*f.value, a.fields[*at].type)].kind != TypeKind::Error;
    }

    // Can `==` compare values of `t` in executable code? (keel-types(7) ENUMS)
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    [[nodiscard]] bool comparable(TypeId t, std::unordered_set<resolve::DefId>& seen) const {
        const Type& x = (*t_)[t_->base(t)];
        if (x.kind == TypeKind::Param) {
            return x.len < bounds_.size() && bounds_[x.len].eq; // `T: Eq` (keel-generics(7))
        }
        if (x.kind != TypeKind::Adt) {
            return true; // integers, bool, (), and what W1 and W2 already allow
        }
        if (!adts_.contains(x.def) || !adts_.at(x.def).is_enum) {
            return false; // a struct
        }
        if (!seen.insert(x.def).second) {
            return true;
        }
        for (const hir::AdtVariant& v : adts_.at(x.def).variants) {
            for (const TypeId p : v.payload) {
                const Type& pt = (*t_)[p];
                const TypeId concrete =
                    pt.kind == TypeKind::Param && pt.len < x.params.size() ? x.params[pt.len] : p;
                if (!comparable(concrete, seen)) {
                    return false;
                }
            }
        }
        return true;
    }

    // ---- match (KEEL-026; keel-control(7) MATCH)

    TypeId match(const ast::MatchExpr& m, std::optional<TypeId> expected) {
        const TypeId subject = deref(infer(*m.subject));
        std::vector<exhaust::Pat> rows;   // the unguarded arms', for exhaustiveness
        std::vector<exhaust::Pat> before; // every earlier unguarded arm, for W0004
        bool all_counted = true;
        literals_.clear();
        const exhaust::Space* space = lenient(subject) ? nullptr : &this->space(subject);
        for (const ast::Arm& arm : m.arms) {
            bool counts = true;
            const std::size_t errors = diags_->error_count();
            const exhaust::Pat p = pattern(*arm.pattern, subject, counts);
            // A pattern already reported says nothing about coverage: one mistake, one message.
            counts = counts && diags_->error_count() == errors;
            if (arm.guard != nullptr) {
                (void)check(*arm.guard, t_->boolean());
            }
            if (space != nullptr && counts && !exhaust::useful(*space, before, p)) {
                report_warning(arm.pattern->span,
                               "this arm is never reached: earlier arms match everything it does",
                               "remove it, or move it above the arm that covers it");
            }
            if (counts && arm.guard == nullptr) {
                before.push_back(p);
                rows.push_back(p);
            }
            all_counted = all_counted && counts;
        }
        const TypeId t = arms(m, expected);
        if (space != nullptr) {
            if (const auto w = exhaust::missing(*space, rows)) {
                report(Code::T0005, m.subject->span,
                       "this `match` does not cover `" + exhaust::show(*space, *w) + "`",
                       std::string(all_counted ? "add an arm for it, or a `_` arm"
                                               : "add an arm for it, or a `_` arm (an arm "
                                                 "matching a `const` with a value that is not "
                                                 "a literal does not count)"));
            }
        }
        return t;
    }

    // The arms' bodies share one type, as the branches of an `if` (keel-control(7) MATCH).
    TypeId arms(const ast::MatchExpr& m, std::optional<TypeId> expected) {
        if (expected) {
            bool failed = false;
            for (const ast::Arm& arm : m.arms) {
                failed = (*t_)[check(*arm.body, *expected)].kind == TypeKind::Error || failed;
            }
            return failed ? t_->error() : *expected;
        }
        const ast::Arm* anchor = nullptr; // the first arm that is not `never` or only literals
        for (const ast::Arm& arm : m.arms) {
            if (!is_flexible(*arm.body)) {
                anchor = &arm;
                break;
            }
        }
        if (anchor == nullptr && !m.arms.empty()) {
            anchor = &m.arms.front();
        }
        if (anchor == nullptr) {
            return t_->never(); // no arms: a match on a type without values
        }
        TypeId t = infer(*anchor->body);
        bool failed = (*t_)[t].kind == TypeKind::Error;
        // a `never` arm (a return or a panic) says nothing: take the next one's type
        for (const ast::Arm& arm : m.arms) {
            if (&arm == anchor) {
                continue;
            }
            if ((*t_)[t].kind == TypeKind::Never) {
                t = infer(*arm.body);
                continue;
            }
            failed = (*t_)[check_operand(*arm.body, t)].kind == TypeKind::Error || failed;
        }
        return failed ? t_->error() : t;
    }

    void report_warning(Span span, std::string message, std::string help) {
        Diagnostic d(Code::W0004, span, std::move(message));
        d.with_help(std::move(help));
        diags_->report(std::move(d));
    }

    // The values of `t`, for exhaust (memoized: a type's space is built once).
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type, which never contains itself
    const exhaust::Space& space(TypeId t) {
        t = t_->strip_refinements(t);
        while ((*t_)[t].kind == TypeKind::Ref) {
            t = (*t_)[t].params[0];
        }
        if (const auto it = spaces_index_.find(t); it != spaces_index_.end()) {
            return *it->second;
        }
        exhaust::Space sp;
        const Type x = (*t_)[t]; // a copy: substitute below may grow the table
        if (x.kind == TypeKind::Bool) {
            sp.kind = exhaust::Space::Kind::Ctors;
            sp.ctors = {{}, {}};
            sp.names = {"false", "true"};
        } else if (x.kind == TypeKind::Int) {
            const IntInfo info = int_info(x.int_kind);
            sp.kind = exhaust::Space::Kind::Ints;
            const exhaust::Int one = 1;
            sp.lo = info.is_signed ? -(one << (info.bits - 1)) : 0;
            sp.hi = info.is_signed ? (one << (info.bits - 1)) - 1 : (one << info.bits) - 1;
        } else if (x.kind == TypeKind::MathInt) {
            sp.kind = exhaust::Space::Kind::Ints;
            const exhaust::Int big = exhaust::Int{1} << 120;
            sp.lo = x.nat ? 0 : -big;
            sp.hi = big;
        } else if (x.kind == TypeKind::Unit) {
            sp.kind = exhaust::Space::Kind::Ctors;
            sp.ctors = {{}};
            sp.names = {"()"};
        } else if (x.kind == TypeKind::Never) {
            sp.kind = exhaust::Space::Kind::Ctors; // no constructors: no values
        } else if (x.kind == TypeKind::Adt && adts_.contains(x.def) && !unsized_.contains(x.def) &&
                   !building_.contains(t)) {
            building_.insert(t);
            adt_space(x, sp);
            building_.erase(t);
        }
        spaces_.push_back(std::move(sp));
        spaces_index_[t] = &spaces_.back();
        return spaces_.back();
    }

    // A struct's one constructor, or an enum's variants, with their fields' spaces.
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type, which never contains itself
    void adt_space(const Type& x, exhaust::Space& sp) {
        const hir::Adt a = adts_.at(x.def); // a copy: space() below may grow the tables
        sp.kind = exhaust::Space::Kind::Ctors;
        if (a.is_enum) {
            for (const hir::AdtVariant& v : a.variants) {
                std::vector<const exhaust::Space*> fields;
                fields.reserve(v.payload.size());
                for (const TypeId p : v.payload) {
                    fields.push_back(&space(t_->substitute(p, x.params)));
                }
                sp.ctors.push_back(std::move(fields));
                sp.names.emplace_back(names_->str(v.name));
            }
            return;
        }
        std::vector<const exhaust::Space*> fields;
        fields.reserve(a.fields.size());
        for (const hir::AdtField& f : a.fields) {
            fields.push_back(&space(f.type));
            sp.field_names.emplace_back(names_->str(f.name));
        }
        sp.ctors = {std::move(fields)};
        sp.names = {std::string(names_->str(a.name))};
        sp.is_struct = true;
    }

    // ---- Patterns: typed against the subject `t`, as exhaust patterns. `counts` turns false for
    // a pattern exhaustiveness cannot judge (a `const` whose value is not a literal).

    // An integer literal's value as written, negated if `negative`; nothing if it does not fit.
    std::optional<exhaust::Int> literal_value(const ast::Expr& e) {
        bool negative = false;
        const ast::LitExpr* lit = flexible(e, negative);
        if (lit == nullptr) {
            if (e.kind == ExprKind::Byte) {
                const std::string_view text = names_->str(as<ast::LitExpr>(e).text);
                return text.size() >= 3 ? static_cast<exhaust::Int>(byte_of(text)) : 0;
            }
            return std::nullopt;
        }
        const Literal v = parse_int(names_->str(lit->text));
        if (v.overflow) {
            return std::nullopt;
        }
        const auto n = static_cast<exhaust::Int>(v.value);
        return negative ? -n : n;
    }
    static std::uint64_t byte_of(std::string_view text) {
        const std::string_view body = text.substr(2, text.size() - 3);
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
            return static_cast<unsigned char>(body[1]);
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    // `t` as match() gives it (the subject, references stripped) or a payload's or field's type
    // as it is: a payload that is a reference binds a reference (BUG-0034).
    exhaust::Pat pattern(const ast::Pattern& p, TypeId t, bool& counts) {
        using exhaust::Pat;
        Pat out;
        switch (p.kind) {
        case ast::PatternKind::Error:
        case ast::PatternKind::Wildcard:
            return out;
        case ast::PatternKind::Binding: {
            const resolve::Use* use = r_->use_of(&p);
            if (use == nullptr) {
                set_def(&p, t); // a new variable
                return out;
            }
            return named_pattern(p, as<ast::BindingPattern>(p).name, {}, false, t, counts);
        }
        case ast::PatternKind::Path: {
            const auto& pp = as<ast::PathPattern>(p);
            return named_pattern(p, pp.path.back(), {}, false, t, counts);
        }
        case ast::PatternKind::Tuple: {
            const auto& tp = as<ast::TuplePattern>(p);
            return named_pattern(p, tp.path.back(), tp.elems, true, t, counts);
        }
        case ast::PatternKind::Struct:
            return struct_pattern(as<ast::StructPattern>(p), t, counts);
        case ast::PatternKind::Literal:
            return literal_pattern(*as<ast::LiteralPattern>(p).value, t, counts);
        case ast::PatternKind::Range: {
            const auto& rp = as<ast::RangePattern>(p);
            if (!is_integer(t)) {
                report(Code::T0001, p.span,
                       "a range pattern matches integers, not `" + t_->name(t) + "`");
                return out;
            }
            (void)check(*rp.lo, t);
            (void)check(*rp.hi, t);
            const auto lo = literal_value(*rp.lo);
            auto hi = literal_value(*rp.hi);
            if (!lo || !hi) {
                counts = false;
                return out;
            }
            if (!rp.inclusive) {
                *hi -= 1;
            }
            if (*lo > *hi) {
                report(Code::T0001, p.span, "this range matches nothing: it is empty",
                       std::string("write the smaller end first"));
                return out;
            }
            out.kind = Pat::Kind::Range;
            out.lo = *lo;
            out.hi = *hi;
            return out;
        }
        }
        return out;
    }

    exhaust::Pat literal_pattern(const ast::Expr& value, TypeId t, bool& counts) {
        using exhaust::Pat;
        Pat out;
        (void)check(value, t);
        if (value.kind == ExprKind::Bool) {
            out.kind = Pat::Kind::Ctor;
            out.ctor = as<ast::LitExpr>(value).value ? 1 : 0;
            return out;
        }
        if (value.kind == ExprKind::Str) {
            const Symbol text = as<ast::LitExpr>(value).text;
            out.kind = Pat::Kind::Ctor; // a constructor of the infinite str space
            out.ctor = literals_.emplace(text, literals_.size()).first->second;
            return out;
        }
        if (const auto v = literal_value(value)) {
            out.kind = Pat::Kind::Range;
            out.lo = *v;
            out.hi = *v;
            return out;
        }
        counts = false;
        return out;
    }

    // A pattern that names a variant (`None`, `Shape.Empty`, `Rect(w, h)`, bare or not) or a
    // `const`. `elems` are a tuple pattern's sub-patterns (`called`).
    exhaust::Pat named_pattern(const ast::Pattern& p, const ast::Ident& name,
                               std::span<const ast::Pattern* const> elems, bool called, TypeId t,
                               bool& counts) {
        const resolve::Use* use = r_->use_of(&p);
        if (use != nullptr && use->def.valid() && r_->defs[use->def].kind == DefKind::Const) {
            walk_patterns(elems);
            return const_pattern(p, use->def, t, counts);
        }
        const auto v = pattern_variant(use, name, t);
        if (!v) {
            walk_patterns(elems);
            return exhaust::Pat{};
        }
        out_->targets[&p] = v->first;
        const Type x = (*t_)[t];
        const std::vector<TypeId> payload = adts_.at(x.def).variants[v->second].payload;
        if (payload.size() != elems.size()) {
            walk_patterns(elems);
            payload_count(p, std::string(names_->str(name.name)), payload.size(), elems.size(),
                          called);
            return exhaust::Pat{};
        }
        exhaust::Pat out;
        out.kind = exhaust::Pat::Kind::Ctor;
        out.ctor = v->second;
        for (std::size_t i = 0; i < elems.size(); ++i) {
            out.kids.push_back(pattern(*elems[i], t_->substitute(payload[i], x.params), counts));
        }
        return out;
    }

    // Sub-patterns of a pattern already reported: walked, so their own mistakes are found.
    void walk_patterns(std::span<const ast::Pattern* const> elems) {
        for (const ast::Pattern* x : elems) {
            bool ignored = true;
            (void)pattern(*x, t_->opaque(), ignored);
        }
    }

    // The variant of `t` a pattern names (bare or not), with its index; reports when none.
    std::optional<std::pair<resolve::DefId, std::size_t>>
    pattern_variant(const resolve::Use* use, const ast::Ident& name, TypeId t) {
        if (use == nullptr || (!use->deferred && !use->def.valid())) {
            return std::nullopt; // N0001 or N0002 was reported
        }
        const std::string n(names_->str(name.name));
        if (use->deferred) {
            auto v = variant_named(t, name.name);
            if (!v && !lenient(t)) {
                report(Code::N0001, name.span,
                       "unknown name `" + n + "`: `" + t_->name(t) + "` has no variant `" + n +
                           "`");
            }
            return v;
        }
        const resolve::Def& d = r_->defs[use->def];
        if (d.kind != DefKind::Variant) {
            report(Code::T0001, name.span,
                   "`" + n + "` is a " + std::string(resolve::kind_name(d.kind)) +
                       ", not a variant");
            return std::nullopt;
        }
        auto v = variant_named(t, d.name);
        if ((!v || v->first != use->def) && !lenient(t)) {
            report(Code::T0001, name.span,
                   "expected a pattern for `" + t_->name(t) + "`, found the variant `" +
                       std::string(names_->str(r_->defs[d.parent].name)) + "." + n + "`");
        }
        return v && v->first == use->def ? v : std::nullopt;
    }

    void payload_count(const ast::Pattern& p, const std::string& vname, std::size_t want,
                       std::size_t found, bool called) {
        const std::string values = std::to_string(want) + " payload value" + (want == 1 ? "" : "s");
        if (!called && want > 0) {
            std::string blanks = "_";
            for (std::size_t i = 1; i < want; ++i) {
                blanks += ", _";
            }
            report(Code::T0002, p.span,
                   "`" + vname + "` has " + values + ": write `" + vname + "(" + blanks + ")`");
            return;
        }
        report(Code::T0002, p.span,
               "`" + vname + "` has " + values + ", found " + std::to_string(found));
    }

    // A `const` in a pattern matches its value: exhaustiveness knows it when it is a literal.
    exhaust::Pat const_pattern(const ast::Pattern& p, resolve::DefId def, TypeId t, bool& counts) {
        exhaust::Pat out;
        const TypeId ct = def_type(def);
        if (!compatible(t, ct)) {
            report(Code::T0001, p.span,
                   "expected a pattern for `" + t_->name(t) + "`, found a `" + t_->name(ct) + "`");
            return out;
        }
        const void* decl = r_->defs[def].decl;
        const std::optional<exhaust::Int> v =
            decl != nullptr
                ? literal_value(*as<ast::ConstItem>(*static_cast<const ast::Item*>(decl)).value)
                : std::nullopt;
        if (!v || !is_integer(t)) {
            counts = false;
            return out;
        }
        out.kind = exhaust::Pat::Kind::Range;
        out.lo = *v;
        out.hi = *v;
        return out;
    }

    // `Point { x, y: 0 }`: the struct `t`, with patterns for the fields named.
    exhaust::Pat struct_pattern(const ast::StructPattern& p, TypeId t, bool& counts) {
        using exhaust::Pat;
        const resolve::Use* use = r_->use_of(&p);
        const Type x = (*t_)[t];
        const bool fits = use != nullptr && use->def.valid() &&
                          r_->defs[use->def].kind == DefKind::Struct && x.kind == TypeKind::Adt &&
                          x.def == use->def;
        if (!fits) {
            for (const ast::FieldPattern& f : p.fields) {
                field_pattern_unchecked(f, t_->opaque());
            }
            if (use != nullptr && use->def.valid() && !lenient(t)) {
                report(Code::T0001, p.span,
                       "expected a pattern for `" + t_->name(t) + "`, found one for `" +
                           std::string(names_->str(r_->defs[use->def].name)) + "`");
            }
            return Pat{};
        }
        out_->targets[&p] = use->def;
        const hir::Adt a = adts_.at(use->def);
        Pat out;
        out.kind = Pat::Kind::Ctor;
        out.ctor = 0;
        out.kids.assign(a.fields.size(), Pat{});
        std::vector<bool> named(a.fields.size(), false);
        for (const ast::FieldPattern& f : p.fields) {
            std::optional<std::size_t> at;
            for (std::size_t i = 0; i < a.fields.size(); ++i) {
                if (a.fields[i].name == f.name.name) {
                    at = i;
                }
            }
            if (!at || named[*at]) {
                bad_field_pattern(a, f, !at);
                continue;
            }
            named[*at] = true;
            visible(a.fields[*at].def, f.name.span, "field");
            if (f.pattern != nullptr) {
                out.kids[*at] = pattern(*f.pattern, a.fields[*at].type, counts);
            } else {
                set_def(&f, t_->strip_refinements(a.fields[*at].type)); // `{ x }` binds x
            }
        }
        return out;
    }

    // A field pattern not checked against a field (its struct pattern was already wrong).
    void field_pattern_unchecked(const ast::FieldPattern& f, TypeId t) {
        if (f.pattern != nullptr) {
            bool ignored = true;
            (void)pattern(*f.pattern, t_->opaque(), ignored);
        } else {
            set_def(&f, t);
        }
    }

    void bad_field_pattern(const hir::Adt& a, const ast::FieldPattern& f, bool unknown) {
        const std::string n(names_->str(f.name.name));
        report(Code::T0004, f.name.span,
               unknown ? "`" + std::string(names_->str(a.name)) + "` has no field `" + n + "`"
                       : "`" + n + "` is named twice",
               unknown ? closest_member(a.def, f.name.name, true) : std::nullopt);
        field_pattern_unchecked(f, t_->error());
    }

    TypeId quantifier(const ast::QuantExpr& q) {
        if (q.range != nullptr) {
            const TypeId r = infer(*q.range); // `forall i in 0..n`: i has the range's type
            set_def(&q, (*t_)[r].kind == TypeKind::Range ? (*t_)[r].params[0] : t_->opaque());
        }
        for (const ast::Param& p : q.typed) {
            set_def(&p, lower(*p.type));
        }
        if (q.trigger != nullptr) {
            (void)infer(*q.trigger);
        }
        (void)check(*q.body, t_->boolean());
        return t_->boolean();
    }

    TypeId if_expr(const ast::IfExpr& i, std::optional<TypeId> expected) {
        (void)check(*i.cond, t_->boolean());
        if (i.otherwise == nullptr) { // no else: the if is (), and a value is missing
            if (expected && !compatible(*expected, t_->unit())) {
                (void)infer(*i.then);
                report(Code::T0001, i.then->span,
                       "expected `" + t_->name(*expected) + "`, found `()`",
                       "an `if` without `else` has no value: add an `else` branch");
                return t_->error();
            }
            (void)check(*i.then, t_->unit());
            return t_->unit();
        }
        if (expected) {
            // if `then` does not fit, the expected type is likely what is wrong: report it once
            if ((*t_)[check(*i.then, *expected)].kind == TypeKind::Error) {
                (void)infer(*i.otherwise);
                return t_->error();
            }
            return (*t_)[check(*i.otherwise, *expected)].kind == TypeKind::Error ? t_->error()
                                                                                 : *expected;
        }
        const auto branch_failed = [&](TypeId checked) {
            return (*t_)[checked].kind == TypeKind::Error;
        };
        if (is_flexible(*i.then) && !is_flexible(*i.otherwise)) { // `if c { 0 } else { n }`
            const TypeId other = infer(*i.otherwise);
            return branch_failed(check_operand(*i.then, other)) ? t_->error() : other;
        }
        const TypeId then = infer(*i.then);
        if ((*t_)[then].kind == TypeKind::Never) {
            return infer(*i.otherwise);
        }
        // a branch that does not match makes the if an error: what uses it says nothing more
        return branch_failed(check_operand(*i.otherwise, then)) ? t_->error() : then;
    }

    TypeId block(const ast::BlockExpr& b, std::optional<TypeId> expected) {
        for (const ast::Stmt* s : b.stmts) {
            stmt(*s);
        }
        if (b.tail != nullptr) {
            const Spec lemma_call(spec_, is_lemma_call(*b.tail)); // a ghost statement (KEEL-041)
            return expected ? check(*b.tail, *expected) : infer(*b.tail);
        }
        TypeId t = t_->unit();
        if (!b.stmts.empty() && diverges(*b.stmts.back())) {
            t = t_->never();
        }
        if (expected) {
            const Span end{b.span.file, b.span.hi > b.span.lo ? b.span.hi - 1 : b.span.hi,
                           b.span.hi};
            const TypeId fits = expect(*expected, t, end); // at the `}`: the value is missing
            // `{ return e }` is never, whatever is expected (BUG-0038)
            return (*t_)[t].kind == TypeKind::Never ? t : fits;
        }
        return t;
    }

    [[nodiscard]] bool diverges(const ast::Stmt& s) const {
        if (s.kind == ast::StmtKind::Return) {
            return true;
        }
        if (s.kind == ast::StmtKind::Expr) {
            const auto t = out_->exprs.find(as<ast::ExprStmt>(s).expr);
            return t != out_->exprs.end() && (*t_)[t->second].kind == TypeKind::Never;
        }
        return false;
    }

    // ---- Statements

    void stmt(const ast::Stmt& s) {
        switch (s.kind) {
        case ast::StmtKind::Let: {
            const auto& l = as<ast::LetStmt>(s);
            const Spec ghost(spec_, l.is_ghost);
            binding(&s, l.type, *l.init);
            return;
        }
        case ast::StmtKind::Var: {
            const auto& v = as<ast::VarStmt>(s);
            binding(&s, v.type, *v.init);
            return;
        }
        case ast::StmtKind::Assign:
            assign(as<ast::AssignStmt>(s));
            return;
        case ast::StmtKind::Expr: {
            const ast::Expr& x = *as<ast::ExprStmt>(s).expr;
            const Spec lemma_call(spec_, is_lemma_call(x)); // a ghost statement: mathematical
            (void)infer(x);
            return;
        }
        case ast::StmtKind::Return: {
            const auto& r = as<ast::ReturnStmt>(s);
            if (r.value != nullptr) {
                (void)check(*r.value, ret_);
            } else {
                (void)expect(ret_, t_->unit(), s.span);
            }
            return;
        }
        case ast::StmtKind::Assert: {
            const Spec proven(spec_, true); // proven, not run: spec
            (void)check(*as<ast::AssertStmt>(s).cond, t_->boolean());
            return;
        }
        case ast::StmtKind::Assume: { // keel-trusted(7)
            trusted_only(s.span, "`assume`");
            const Spec believed(spec_, true);
            (void)check(*as<ast::AssumeStmt>(s).cond, t_->boolean());
            return;
        }
        case ast::StmtKind::Trusted: {
            ++trusted_;
            (void)check(*as<ast::TrustedStmt>(s).body, t_->unit());
            --trusted_;
            return;
        }
        case ast::StmtKind::While: {
            const auto& w = as<ast::WhileStmt>(s);
            (void)check(*w.cond, t_->boolean());
            clauses(w.clauses);
            (void)check(*w.body, t_->unit());
            return;
        }
        case ast::StmtKind::For: {
            const auto& f = as<ast::ForStmt>(s);
            const TypeId r = infer(*f.range);
            TypeId var = t_->opaque();
            if ((*t_)[r].kind == TypeKind::Range) {
                var = (*t_)[r].params[0];
            } else if (!lenient(r)) {
                report(Code::T0001, f.range->span,
                       "a `for` loop runs over a range like `0..n`, not `" + t_->name(r) + "`");
                var = t_->error();
            }
            set_def(&s, var);
            clauses(f.clauses);
            (void)check(*f.body, t_->unit());
            return;
        }
        case ast::StmtKind::Reveal:
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::Error:
            return;
        }
    }

    [[nodiscard]] bool is_lemma_call(const ast::Expr& e) const {
        if (e.kind != ExprKind::Call) {
            return false;
        }
        const resolve::Use* use = r_->use_of(as<ast::CallExpr>(e).callee);
        return use != nullptr && use->def.valid() && r_->defs[use->def].kind == DefKind::Lemma;
    }

    void clauses(std::span<const ast::LoopClause> cs) {
        const Spec in_clause(spec_, true);
        for (const ast::LoopClause& c : cs) {
            if (c.kind == ast::LoopClauseKind::Invariant) {
                (void)check(*c.expr, t_->boolean());
            } else {
                (void)integer(*c.expr, infer(*c.expr));
            }
        }
    }

    void binding(const void* decl, const ast::Type* annotation, const ast::Expr& init) {
        if (annotation != nullptr) {
            const TypeId t = lower(*annotation);
            (void)check(init, t);
            set_def(decl, t);
            return;
        }
        set_def(decl, infer(init));
    }

    void assign(const ast::AssignStmt& a) {
        const TypeId place = place_type(*a.place);
        if (a.op == ast::AssignOp::Set) {
            (void)check_operand(*a.value, place);
            return;
        }
        if (!is_integer(place)) { // `+=` and friends need an integer; the value then has no target
            (void)integer(*a.place, place);
            (void)infer(*a.value);
            return;
        }
        (void)check_operand(*a.value, place);
    }

    // The place's type; T0006 if it is a name that cannot be assigned (keel-types(7)).
    TypeId place_type(const ast::Expr& place) {
        const TypeId t = infer(place);
        if (place.kind != ExprKind::Name) { // a field, an element or `*p` (BUG-0031)
            if (lenient(t)) {
                return t;
            }
            if (const auto why = immutable(place)) {
                report(Code::T0006, place.span, "cannot assign to " + *why, mutable_help(place));
                return t_->error();
            }
            return t;
        }
        const resolve::Use* use = r_->use_of(&place);
        if (use == nullptr || !use->def.valid()) {
            return t;
        }
        const resolve::Def& d = r_->defs[use->def];
        const std::string name(names_->str(d.name));
        if (d.kind == DefKind::Local && d.is_mut) {
            return t;
        }
        if (d.kind == DefKind::Local) {
            report(Code::T0006, place.span, "cannot assign to `" + name + "`: it is a `let`",
                   "declare it with `var " + name + "`");
        } else if (d.kind == DefKind::Param) {
            report(Code::T0006, place.span, "cannot assign to the parameter `" + name + "`",
                   "copy it first: `var " + name + "2 = " + name + "`");
        } else {
            report(Code::T0006, place.span,
                   "cannot assign to `" + name + "`: it is a " +
                       std::string(resolve::kind_name(d.kind)));
        }
        return t_->error();
    }

    const resolve::Resolution* r_;
    const Interner* names_;
    DiagSink* diags_;
    Typing* out_;
    int trusted_ = 0;
    int members_ = 0;                   // inside an impl: its fns are methods (KEEL-081)
    bool naked_ = false;                // checking a @naked fn's body (keel-layout(7))
    std::optional<Span> panic_handler_; // the program's @panic_handler, once it is seen
    std::unordered_map<resolve::DefId, ItemLayout> layout_; // @repr(C), @packed, @align (KEEL-083)
    std::map<std::string, Span, std::less<>>
        exports_;         // each `@export` name, once     // > 0 inside a trusted fn or block
                          // (keel-trusted(7))
    resolve::DefId item_; // the item whose body is being checked (KEEL-025: its module)
    std::unordered_map<resolve::DefId, TypeId> type_params_; // each `T`'s param type (KEEL-090)
    // KEEL-027: a generic function's type parameters (its impl's first), with their bounds
    std::unordered_map<resolve::DefId, Generic> generics_;
    std::vector<Bounds> bounds_; // the function being checked: its parameters' bounds
    std::unordered_map<resolve::DefId, std::vector<Bounds>> adt_bounds_; // a struct's (KEEL-095)
    std::unordered_map<resolve::DefId, std::vector<std::string>> adt_param_names_;
    struct PendingBound {   // a type argument written for a struct's parameter, and the bounds of
        resolve::DefId def; // the generic it was written in
        std::size_t param = 0;
        TypeId arg;
        Span span;
        std::vector<Bounds> context;
    };
    std::vector<PendingBound> pending_bounds_;
    // which of the parameters in scope are const parameters: the signature's or the body's
    std::vector<bool> const_slots_;
    // each struct's and enum's parameters: which are const parameters (KEEL-125)
    std::unordered_map<resolve::DefId, std::vector<bool>> adt_consts_;
    std::unordered_map<const ast::Item*, TypeId> impl_self_;       // each impl's type: its `Self`
    std::unordered_map<std::string, resolve::DefId> builtin_defs_; // `u32`'s, `bool`'s
    std::unordered_set<resolve::DefId> drop_methods_;  // `drop` of each impl of Drop (KEEL-073)
    std::unordered_set<resolve::DefId> trait_methods_; // the impls' methods of traits
    TypeTable* t_;
    // KEEL-026: structs and enums, their methods, aliases, the self of each invariant and where,
    // the types that contain themselves, and the value spaces built for exhaustiveness.
    std::unordered_map<resolve::DefId, hir::Adt> adts_;
    std::unordered_map<resolve::DefId, std::vector<Method>> methods_;
    std::unordered_map<resolve::DefId, TypeId> aliases_;
    std::unordered_set<resolve::DefId> resolving_;
    std::unordered_map<resolve::DefId, resolve::DefId> self_of_;
    std::unordered_set<resolve::DefId> unsized_;
    std::deque<exhaust::Space> spaces_;
    std::unordered_map<TypeId, const exhaust::Space*> spaces_index_;
    std::unordered_set<TypeId> building_;
    std::map<Symbol, std::size_t> literals_; // a match's str literals, as constructors
    TypeId ret_;        // the current function's return type, for `result` and `return`
    bool spec_ = false; // in a contract, law, spec fn or ghost code: integers are mathematical

    // Sets spec_ for its lifetime (keel-types(7): integers in contracts are mathematical).
    class Spec {
      public:
        Spec(bool& flag, bool on) : flag_(&flag), saved_(flag) { flag = flag || on; }
        Spec(const Spec&) = delete;
        Spec& operator=(const Spec&) = delete;
        Spec(Spec&&) = delete;
        Spec& operator=(Spec&&) = delete;
        ~Spec() { *flag_ = saved_; }

      private:
        bool* flag_;
        bool saved_;
    };
};
// NOLINTEND(misc-no-recursion)

} // namespace

Typing check(const ast::Module& module, const resolve::Resolution& resolution,
             const Interner& names, DiagSink& diags) {
    Typing out;
    Checker(resolution, names, diags, out).module(module);
    check_modes(module, resolution, names, out, diags);
    return out;
}

} // namespace keel::types
