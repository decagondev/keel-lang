// Includes its own public header first, which proves the header is self-contained.
#include "keel/resolve.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_set>
#include <utility>

// Name resolution for a package's modules (KEEL-020, KEEL-025). Four phases: declare every
// module's items (so order does not matter), resolve each module's imports, find import cycles,
// then walk each body with a stack of scopes. Every rule is in keel-modules(7) NAMES IN A MODULE
// and USE; the lookup order is: blocks (innermost first), parameters, module items and imports,
// the prelude and built-in names. Modules are taken in name order, so nothing depends on the
// order their files were found in.

namespace keel::resolve {

std::string_view kind_name(DefKind kind) noexcept {
    static constexpr std::array<std::string_view, 21> kNames = {
        "fn",           "spec fn",    "lemma",          "law",
        "struct",       "enum",       "variant",        "type",
        "trait",        "const",      "test",           "import",
        "param",        "self",       "local",          "field",
        "builtin type", "builtin fn", "type parameter", "const parameter",
        "type"};
    return kNames.at(static_cast<std::size_t>(kind));
}

DefId DefTable::add(Def def) {
    defs_.push_back(def);
    return DefId(static_cast<DefId::Raw>(defs_.size() - 1));
}

const Def& DefTable::operator[](DefId id) const {
    KEEL_ASSERT(id.valid() && id.raw() < defs_.size(), "DefId out of range");
    return defs_[id.raw()];
}

const Use* Resolution::use_of(const void* node) const {
    const auto it = uses.find(node);
    return it == uses.end() ? nullptr : &it->second;
}

DefId Resolution::decl_of(const void* node) const {
    const auto it = decls.find(node);
    return it == decls.end() ? DefId{} : it->second;
}

std::size_t edit_distance(std::string_view a, std::string_view b) {
    // d[i][j]: distance between a[0..i) and b[0..j), with adjacent transpositions costing 1.
    std::vector<std::vector<std::size_t>> d(a.size() + 1, std::vector<std::size_t>(b.size() + 1));
    for (std::size_t i = 0; i <= a.size(); ++i) {
        d[i][0] = i;
    }
    for (std::size_t j = 0; j <= b.size(); ++j) {
        d[0][j] = j;
    }
    for (std::size_t i = 1; i <= a.size(); ++i) {
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const std::size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
            }
        }
    }
    return d[a.size()][b.size()];
}

namespace {

using ast::as;

// Where a name is being used: which special names are valid (keel-modules(7)).
struct Ctx {
    bool result_ok = false; // ensures
    bool old_ok = false;    // ensures, loop invariants
    bool in_test = false;   // expect
    DefId self;             // the method's self, the struct in its invariant, an alias's value
    bool quiet = false;     // inside an item with a syntax error: report nothing
};

using Scope = std::vector<std::pair<Symbol, DefId>>; // small: a linear search beats hashing

// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
class Resolver {
  public:
    Resolver(Interner& names, DiagSink& diags) : names_(&names), diags_(&diags) {}

    Resolution run(std::span<const Unit> given) {
        universe();
        std::vector<Unit> units(given.begin(), given.end());
        std::stable_sort(units.begin(), units.end(),
                         [](const Unit& a, const Unit& b) { return a.name < b.name; });
        units_.resize(units.size());
        out_.imports.resize(units.size());
        for (std::size_t i = 0; i < units.size(); ++i) {
            units_[i].module = units[i].module;
            out_.modules.push_back(units[i].name);
        }
        each_unit([&](const ast::Module& m) {
            for (const ast::Item* it : m.items) {
                lost_item_ = lost_item_ || it->kind == ast::ItemKind::Error;
            }
            for (const ast::Item* it : m.items) {
                if (const auto id = declare_item(*it, true)) {
                    out_.items.push_back(*id);
                }
            }
        });
        each_unit([&](const ast::Module& m) {
            for (const ast::Item* it : m.items) {
                if (it->kind == ast::ItemKind::Use) {
                    import(as<ast::UseItem>(*it), *it);
                }
            }
        });
        cycles();
        each_unit([&](const ast::Module& m) {
            for (const ast::Item* it : m.items) {
                Ctx ctx;
                ctx.quiet = ast::has_errors(*it, *names_);
                resolve_item(*it, ctx, false);
            }
        });
        for (std::vector<std::uint32_t>& to : out_.imports) {
            std::sort(to.begin(), to.end());
            to.erase(std::unique(to.begin(), to.end()), to.end());
        }
        return std::move(out_);
    }

  private:
    // ---- Definitions

    DefId define(DefKind kind, Symbol name, Span span, const void* decl, DefId parent = {},
                 bool is_pub = false, bool is_ghost = false, bool is_mut = false) {
        Def d;
        d.kind = kind;
        d.name = name;
        d.span = span;
        d.decl = decl;
        d.parent = parent;
        d.is_pub = is_pub;
        d.is_ghost = is_ghost;
        d.is_mut = is_mut;
        d.module = cur_;
        const DefId id = out_.defs.add(d);
        if (decl != nullptr) {
            out_.decls[decl] = id;
        }
        return id;
    }

    // Adds `name` to `scope`, or reports N0002 if the scope has it already.
    void bind(Scope& scope, Symbol name, DefId id, const Ctx& ctx) {
        const auto it = std::find_if(scope.begin(), scope.end(),
                                     [&](const auto& entry) { return entry.first == name; });
        if (it == scope.end()) {
            scope.emplace_back(name, id);
            return;
        }
        if (!ctx.quiet) {
            const Def& first = out_.defs[it->second];
            Diagnostic d(Code::N0002, out_.defs[id].span,
                         "`" + std::string(names_->str(name)) + "` is defined twice");
            if (first.span.hi > first.span.lo) {
                d.with_label(first.span, "first defined here");
            }
            diags_->report(std::move(d));
        }
    }

    // The prelude and built-in names (keel-modules(7) PRELUDE): one scope below the module's.
    void universe() {
        const auto add = [&](DefKind kind, std::string_view name, DefId parent = {}) {
            return define(kind, names_->intern(name), {}, nullptr, parent);
        };
        for (const std::string_view t :
             {"i8", "i16", "i32", "i64", "isize", "u8", "u16", "u32", "u64", "usize", "bool", "str",
              "int", "nat", "seq", "set", "map"}) {
            universe_.emplace_back(names_->intern(t), add(DefKind::BuiltinType, t));
        }
        for (const std::string_view f : {"panic", "unreachable", "min", "max", "slice_from_raw",
                                         "slice_from_raw_mut", "size_of", "align_of"}) {
            universe_.emplace_back(names_->intern(f), add(DefKind::BuiltinFn, f));
        }
        expect_ = add(DefKind::BuiltinFn, "expect"); // test blocks only: see lookup()
        for (const std::string_view t : {"Eq", "Ord", "Copy", "Int", "Drop", "Hash", "Default"}) {
            universe_.emplace_back(names_->intern(t), add(DefKind::Trait, t));
        }
        // Option and Result export their variants; Ordering's are only reachable as
        // Ordering.Less, or bare where the type says so.
        const auto prelude_enum = [&](std::string_view name,
                                      std::initializer_list<std::string_view> variants,
                                      bool exported) {
            const DefId e = add(DefKind::Enum, name);
            universe_.emplace_back(names_->intern(name), e);
            for (const std::string_view v : variants) {
                const DefId vid = add(DefKind::Variant, v, e);
                variants_[e].emplace_back(names_->intern(v), vid);
                ++variant_names_[names_->intern(v)];
                if (exported) {
                    universe_.emplace_back(names_->intern(v), vid);
                }
            }
        };
        prelude_enum("Ordering", {"Less", "Equal", "Greater"}, false);
        prelude_enum("Option", {"Some", "None"}, true);
        prelude_enum("Result", {"Ok", "Err"}, true);
    }

    static DefKind fn_kind(const ast::FnItem& fn) {
        if (fn.is_lemma) {
            return DefKind::Lemma;
        }
        return fn.is_spec ? DefKind::SpecFn : DefKind::Fn;
    }

    // A trait's members; std.core's pub traits are the prelude's (keel-generics(7) CORE TRAITS).
    void declare_trait(const ast::TraitItem& tr, DefId id) {
        if (out_.modules[cur_] == "std.core" && tr.is_pub) { // the prelude's Eq, Ord, Drop
            for (auto& [n, u] : universe_) {
                if (n == tr.name.name && out_.defs[u].kind == DefKind::Trait) {
                    u = id;
                }
            }
        }
        for (const ast::Item* member : tr.items) {
            (void)declare_item(*member, false); // methods and laws: reached through a type
        }
    }

    // Pass 1: an item's DefId, and its fields or variants; also impl members (not in module scope).
    std::optional<DefId> declare_item(const ast::Item& it, bool top_level) {
        Ctx quiet_unless_clean;
        quiet_unless_clean.quiet = ast::has_errors(it, *names_);
        const auto named = [&](DefKind kind, const ast::Ident& name) {
            const DefId id = define(kind, name.name, name.span, &it, {}, it.is_pub);
            if (top_level) {
                if (std::any_of(module_.begin(), module_.end(),
                                [&](const auto& e) { return e.first == name.name; })) {
                    ambiguous_.insert(name.name); // defined twice: neither wins (keel-modules(7))
                }
                bind(module_, name.name, id, quiet_unless_clean);
            }
            return id;
        };
        DefId id;
        switch (it.kind) {
        case ast::ItemKind::Error:
            return std::nullopt;
        case ast::ItemKind::Fn: {
            const auto& fn = as<ast::FnItem>(it);
            id = named(fn_kind(fn), fn.name);
            break;
        }
        case ast::ItemKind::Law:
            id = named(DefKind::Law, as<ast::LawItem>(it).name);
            break;
        case ast::ItemKind::Const: {
            const auto& c = as<ast::ConstItem>(it);
            // `const _ = assert(c)` names nothing, so it may repeat (keel-layout(7))
            id = c.is_assert ? define(DefKind::Const, c.name.name, c.name.span, &it)
                             : named(DefKind::Const, c.name);
            break;
        }
        case ast::ItemKind::Alias:
            id = named(DefKind::Alias, as<ast::AliasItem>(it).name);
            break;
        case ast::ItemKind::Struct: {
            const auto& st = as<ast::StructItem>(it);
            id = named(DefKind::Struct, st.name);
            Scope fields;
            for (const ast::Field& f : st.fields) {
                bind(fields, f.name.name,
                     define(DefKind::Field, f.name.name, f.name.span, &f, id, f.is_pub),
                     quiet_unless_clean);
            }
            fields_[id] = std::move(fields);
            break;
        }
        case ast::ItemKind::Enum: {
            const auto& en = as<ast::EnumItem>(it);
            id = named(DefKind::Enum, en.name);
            Scope variants;
            for (const ast::Variant& v : en.variants) {
                bind(variants, v.name.name,
                     define(DefKind::Variant, v.name.name, v.name.span, &v, id),
                     quiet_unless_clean);
                ++variant_names_[v.name.name];
            }
            variants_[id] = std::move(variants);
            break;
        }
        case ast::ItemKind::Use: {
            const auto& u = as<ast::UseItem>(it);
            if (!u.path.empty() && u.braces && names_->str(u.path[0].name) == "std" &&
                !unit_named(joined(u.path))) {
                for (const ast::Ident& n : u.names) { // std's items: opaque until KEEL-090
                    (void)named(DefKind::Import, n);
                }
                return std::nullopt;
            }
            if (u.path.empty() || u.braces) {
                return std::nullopt; // `use a.{x}` defines `x`, once the modules are known
            }
            id = named(DefKind::Import, u.path.back());
            break;
        }
        case ast::ItemKind::Test:
            id = define(DefKind::Test, as<ast::TestItem>(it).name, {}, &it);
            break;
        case ast::ItemKind::Trait: {
            const auto& tr = as<ast::TraitItem>(it);
            id = named(DefKind::Trait, tr.name);
            declare_trait(tr, id);
            break;
        }
        case ast::ItemKind::Impl:
            for (const ast::Item* member : as<ast::ImplItem>(it).items) {
                (void)declare_item(*member, false); // methods: reached through a value or a path
            }
            return std::nullopt;
        }
        return id;
    }

    // ---- Lookup

    [[nodiscard]] std::optional<DefId> lookup(Symbol name, const Ctx& ctx) const {
        for (const Scope& scope : std::views::reverse(scopes_)) {    // innermost block first
            for (const auto& [n, id] : std::views::reverse(scope)) { // the latest let first
                if (n == name) {
                    return id;
                }
            }
        }
        if (ambiguous_.contains(name)) {
            return DefId{}; // found, but defined twice: refers to neither
        }
        for (const Scope* s : {&module_, &universe_}) {
            for (const auto& [n, id] : *s) {
                if (n == name) {
                    return id;
                }
            }
        }
        if (ctx.in_test && names_->str(name) == "expect") {
            return expect_;
        }
        return std::nullopt;
    }

    // Every name visible here, for suggestions.
    [[nodiscard]] std::vector<Symbol> visible(const Ctx& ctx) const {
        std::vector<Symbol> out;
        for (const Scope* s : {&module_, &universe_}) {
            for (const auto& entry : *s) {
                out.push_back(entry.first);
            }
        }
        for (const Scope& s : scopes_) {
            for (const auto& entry : s) {
                out.push_back(entry.first);
            }
        }
        if (ctx.in_test) {
            out.push_back(out_.defs[expect_].name);
        }
        return out;
    }

    // The unique candidate closest to `name`, if one is close enough (keel-modules(7)): one edit
    // for names of up to four characters, two for longer ones, and nothing on a tie.
    [[nodiscard]] std::optional<std::string> suggest(std::string_view name,
                                                     const std::vector<Symbol>& candidates) const {
        const std::size_t limit = name.size() <= 4 ? 1 : 2;
        std::size_t best = limit + 1;
        std::vector<std::string_view> at_best;
        for (const Symbol s : candidates) {
            const std::string_view cand = names_->str(s);
            const std::size_t dist = cand == name ? limit + 1 : edit_distance(name, cand);
            if (dist > limit || dist > best) {
                continue;
            }
            if (dist < best) {
                best = dist;
                at_best.clear();
            }
            if (std::find(at_best.begin(), at_best.end(), cand) == at_best.end()) {
                at_best.push_back(cand);
            }
        }
        if (at_best.size() != 1) {
            return std::nullopt;
        }
        return "did you mean `" + std::string(at_best[0]) + "`?";
    }

    // The standard modules a program can `use` (W1: std.io(3) only).
    static bool is_std_module(std::string_view name) { return name == "io"; }

    void unknown(Symbol name, Span span, const Ctx& ctx, const std::string& message = {},
                 const Scope* only = nullptr) {
        if (ctx.quiet || lost_item_) {
            return;
        }
        const std::string_view text = names_->str(name);
        Diagnostic d(Code::N0001, span,
                     message.empty() ? "unknown name `" + std::string(text) + "`" : message);
        std::vector<Symbol> candidates;
        if (only != nullptr) {
            for (const auto& entry : *only) {
                candidates.push_back(entry.first);
            }
        } else {
            candidates = visible(ctx);
        }
        if (only == nullptr && is_std_module(text)) {
            // `io.println` without `use std.io`: the import is the fix, not a lookalike name
            d.with_help("add `use std." + std::string(text) + "` to import the module");
        } else if (const auto help = suggest(text, candidates)) {
            d.with_help(*help);
        }
        diags_->report(std::move(d));
    }

    void report(Code code, Span span, std::string message, const Ctx& ctx) {
        if (!ctx.quiet) {
            diags_->report(Diagnostic(code, span, std::move(message)));
        }
    }

    // A path used as a value, type or pattern: its head is looked up; `Enum.Variant` names the
    // variant. A bare unknown name that some enum in scope has as a variant is deferred.
    void resolve_path(const void* key, std::span<const ast::Ident> path, const Ctx& ctx) {
        if (path.empty()) {
            return;
        }
        const auto head = lookup(path[0].name, ctx);
        if (!head) {
            if (path.size() == 1 && variant_names_.contains(path[0].name)) {
                out_.uses[key] = Use{DefId{}, true, path[0].span};
                return;
            }
            unknown(path[0].name, path[0].span, ctx);
            return;
        }
        if (!head->valid()) { // defined twice: N0002 says so
            out_.uses[key] = Use{DefId{}, false, path[0].span};
            return;
        }
        if (const auto m = module_of_.find(*head); m != module_of_.end() && path.size() >= 2) {
            module_path(key, m->second, path.subspan(1), ctx); // `geom.Shape.Circle`
            return;
        }
        if (path.size() >= 2 && out_.defs[*head].kind == DefKind::Enum) {
            if (const auto v = variant(*head, path[1], ctx)) {
                out_.uses[key] = Use{*v, false, path[1].span};
            }
            return;
        }
        out_.uses[key] = Use{*head, false, path[0].span};
    }

    // The rest of a path after an imported module's name: an item of it, or an enum's variant.
    void module_path(const void* key, std::uint32_t module, std::span<const ast::Ident> rest,
                     const Ctx& ctx) {
        const auto item = member(module, rest[0], ctx);
        if (!item) {
            return;
        }
        if (!item->valid()) { // defined twice there: N0002 says so, and the path goes no further
            out_.uses[key] = Use{DefId{}, false, rest[0].span}; // (BUG-0079)
            return;
        }
        if (rest.size() >= 2 && out_.defs[*item].kind == DefKind::Enum) {
            if (const auto v = variant(*item, rest[1], ctx)) {
                out_.uses[key] = Use{*v, false, rest[1].span};
            }
            return;
        }
        out_.uses[key] = Use{*item, false, rest[0].span};
    }

    std::optional<DefId> variant(DefId enum_id, const ast::Ident& name, const Ctx& ctx) {
        const Scope& vs = variants_[enum_id];
        for (const auto& [n, id] : vs) {
            if (n == name.name) {
                return id;
            }
        }
        unknown(name.name, name.span, ctx,
                "no variant `" + std::string(names_->str(name.name)) + "` in `" +
                    std::string(names_->str(out_.defs[enum_id].name)) + "`",
                &vs);
        return std::nullopt;
    }

    // ---- Locals

    // ---- Modules (KEEL-025)

    // Runs `f` on each module in order, with its scope as the module scope.
    template <typename F> void each_unit(F f) {
        for (std::size_t i = 0; i < units_.size(); ++i) {
            cur_ = static_cast<std::uint32_t>(i);
            std::swap(module_, units_[i].scope);
            std::swap(ambiguous_, units_[i].ambiguous);
            lost_item_ = units_[i].lost;
            f(*units_[i].module);
            units_[i].lost = lost_item_;
            std::swap(ambiguous_, units_[i].ambiguous);
            std::swap(module_, units_[i].scope);
        }
        cur_ = 0;
    }

    [[nodiscard]] std::optional<std::uint32_t> unit_named(const std::string& name) const {
        for (std::size_t i = 0; i < out_.modules.size(); ++i) {
            if (out_.modules[i] == name && !name.empty()) { // the root cannot be named
                return static_cast<std::uint32_t>(i);
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::string joined(std::span<const ast::Ident> path) const {
        std::string out;
        for (const ast::Ident& seg : path) {
            out += (out.empty() ? "" : ".") + std::string(names_->str(seg.name));
        }
        return out;
    }

    // `use a.b` or `use a.b.{x, y}` in the current module (keel-modules(7) USE).
    void import(const ast::UseItem& u, const ast::Item& it) {
        Ctx ctx;
        ctx.quiet = ast::has_errors(it, *names_);
        const std::string name = joined(u.path);
        if (u.path.empty() || (names_->str(u.path[0].name) == "std" && !unit_named(name))) {
            return; // std.io (W1), and std modules not written in Keel yet: opaque (KEEL-090)
        }
        const auto target = unit_named(name);
        if (!target) {
            no_module(name, u.path, ctx);
            return;
        }
        out_.imports[cur_].push_back(*target);
        const auto edge = std::make_pair(cur_, *target);
        if (!import_spans_.contains(edge)) {
            import_spans_[edge] = u.path.back().span;
        }
        if (!u.braces) {
            module_of_[out_.decl_of(&it)] = *target;
            return;
        }
        for (const ast::Ident& n : u.names) {
            const auto found = member(*target, n, ctx);
            if (!found || !found->valid()) {
                continue;
            }
            const auto there = std::find_if(module_.begin(), module_.end(),
                                            [&](const auto& e) { return e.first == n.name; });
            if (there == module_.end()) {
                module_.emplace_back(n.name, *found);
                continue;
            }
            ambiguous_.insert(n.name); // defined twice: neither wins
            if (!ctx.quiet) {
                Diagnostic d(Code::N0002, n.span,
                             "`" + std::string(names_->str(n.name)) + "` is defined twice");
                const Def& first = out_.defs[there->second];
                if (first.module == cur_ && first.span.hi > first.span.lo) {
                    d.with_label(first.span, "first defined here");
                }
                diags_->report(std::move(d));
            }
        }
    }

    // N0001 for a module that does not exist, with the closest module name suggested.
    void no_module(const std::string& name, std::span<const ast::Ident> path, const Ctx& ctx) {
        if (ctx.quiet) {
            return;
        }
        Span span = path.front().span;
        span.hi = path.back().span.hi;
        Diagnostic d(Code::N0001, span, "no module `" + name + "` in this package");
        std::size_t best = name.size() <= 4 ? 2 : 3;
        std::vector<std::string_view> at_best;
        for (const std::string& m : out_.modules) {
            if (m.empty()) {
                continue;
            }
            const std::size_t dist = edit_distance(name, m);
            if (dist < best) {
                best = dist;
                at_best = {m};
            } else if (dist == best) {
                at_best.push_back(m);
            }
        }
        if (at_best.size() == 1) {
            d.with_help("did you mean `" + std::string(at_best[0]) + "`?");
        }
        diags_->report(std::move(d));
    }

    // Item `name` of module `module`, named from the current one: it must be defined there (not
    // imported there) and, from another module, `pub` (N0003). The item is returned even when it
    // is private, so its uses get no further errors.
    std::optional<DefId> member(std::uint32_t module, const ast::Ident& name, const Ctx& ctx) {
        const Scope& scope = module == cur_ ? module_ : units_[module].scope;
        const auto& ambiguous = module == cur_ ? ambiguous_ : units_[module].ambiguous;
        if (ambiguous.contains(name.name)) {
            return DefId{}; // defined twice there: N0002 said so
        }
        Scope own;
        for (const auto& [n, id] : scope) {
            if (out_.defs[id].module == module && out_.defs[id].kind != DefKind::Import) {
                own.emplace_back(n, id);
            }
        }
        const auto it = std::find_if(own.begin(), own.end(),
                                     [&](const auto& e) { return e.first == name.name; });
        const std::string mod = out_.modules[module];
        if (it == own.end()) {
            unknown(name.name, name.span, ctx,
                    "no `" + std::string(names_->str(name.name)) + "` in module `" + mod + "`",
                    &own);
            return std::nullopt;
        }
        const Def& d = out_.defs[it->second];
        if (!d.is_pub && module != cur_ && !ctx.quiet) {
            Diagnostic diag(Code::N0003, name.span,
                            "`" + std::string(names_->str(name.name)) + "` is private to module `" +
                                mod + "`");
            diag.with_label(d.span, "defined here, without `pub`");
            diag.with_help("mark it `pub` in `" + mod + "`, or use something that is");
            diags_->report(std::move(diag));
        }
        return it->second;
    }

    // N0004 once per cycle, at the `use` that closes it: a depth-first search in module order.
    void cycles() {
        std::vector<int> state(units_.size(), 0); // 0 new, 1 on the stack, 2 done
        std::vector<std::uint32_t> stack;
        const auto visit = [&](const auto& self, std::uint32_t u) -> void {
            state[u] = 1;
            stack.push_back(u);
            std::vector<std::uint32_t> to = out_.imports[u];
            std::sort(to.begin(), to.end());
            to.erase(std::unique(to.begin(), to.end()), to.end());
            for (const std::uint32_t v : to) {
                if (state[v] == 1) {
                    cycle_found(stack, u, v);
                } else if (state[v] == 0) {
                    self(self, v);
                }
            }
            stack.pop_back();
            state[u] = 2;
        };
        for (std::uint32_t u = 0; u < units_.size(); ++u) {
            if (state[u] == 0) {
                visit(visit, u);
            }
        }
    }
    void cycle_found(const std::vector<std::uint32_t>& stack, std::uint32_t from,
                     std::uint32_t to) {
        const auto start = std::find(stack.begin(), stack.end(), to);
        std::string path;
        for (auto it = start; it != stack.end(); ++it) {
            path += out_.modules[*it].empty() ? "(root)" : out_.modules[*it];
            path += " -> ";
        }
        path += out_.modules[to];
        Diagnostic d(Code::N0004, import_spans_.at({from, to}),
                     "`use " + out_.modules[to] + "` makes an import cycle: " + path);
        d.with_help("move what both modules need into a third module that both import");
        diags_->report(std::move(d));
    }

    void push() { scopes_.emplace_back(); }
    void pop() { scopes_.pop_back(); }

    // A local in the innermost scope; it may shadow an earlier one, even in the same block. W0003
    // if it hides a parameter of the enclosing function. In a pattern, two bindings of one name are
    // N0002 (`pattern_names_` holds the current pattern's).
    DefId local(const ast::Ident& name, const void* decl, const Ctx& ctx, bool ghost = false,
                bool is_mut = false) {
        const DefId id =
            define(DefKind::Local, name.name, name.span, decl, {}, false, ghost, is_mut);
        if (!name.name.valid()) {
            return id; // let _ = e
        }
        const bool hides_param = std::any_of(params_.begin(), params_.end(),
                                             [&](const auto& p) { return p.first == name.name; });
        if (hides_param && !ctx.quiet) {
            diags_->report(
                Diagnostic(Code::W0003, name.span,
                           "`" + std::string(names_->str(name.name)) + "` hides a parameter")
                    .with_help("rename it, so `old(" + std::string(names_->str(name.name)) +
                               ")` keeps meaning the parameter"));
        }
        if (in_pattern_) {
            bind(pattern_names_, name.name, id, ctx);
        }
        scopes_.back().emplace_back(name.name, id); // lookup searches newest first
        return id;
    }

    // The parameter scope of a function or law; `self_def` receives the self parameter, if any.
    void params(std::span<const ast::Param> ps, bool in_impl, const Ctx& ctx, DefId& self_def) {
        for (const ast::Param& p : ps) {
            if (p.self_kind != ast::SelfKind::None) {
                if (!in_impl) {
                    report(Code::N0007, p.span, "`self` parameter outside an impl", ctx);
                }
                self_def = define(DefKind::SelfParam, names_->intern("self"), p.span, &p);
                continue;
            }
            type(*p.type, ctx);
            const DefId id = define(DefKind::Param, p.name.name, p.name.span, &p);
            bind(params_, p.name.name, id, ctx);
        }
        scopes_.push_back(params_);
    }

    // ---- Pass 2: items

    void resolve_item(const ast::Item& it, Ctx ctx, bool in_impl) {
        switch (it.kind) {
        case ast::ItemKind::Error:
        case ast::ItemKind::Use:
            return;
        case ast::ItemKind::Fn:
            fn(as<ast::FnItem>(it), ctx, in_impl);
            return;
        case ast::ItemKind::Law:
            law(as<ast::LawItem>(it), ctx);
            return;
        case ast::ItemKind::Const: {
            const auto& c = as<ast::ConstItem>(it);
            if (c.type != nullptr) {
                type(*c.type, ctx);
            }
            expr(*c.value, ctx);
            return;
        }
        case ast::ItemKind::Struct: {
            const auto& st = as<ast::StructItem>(it);
            type_params(st.type_params, st.const_params, ctx); // struct Pair<A, B> (KEEL-027)
            bounds(st.bounds, ctx);
            for (const ast::Field& f : st.fields) {
                type(*f.type, ctx);
            }
            if (st.invariant != nullptr) { // the fields by name, and self
                const DefId sid = out_.decl_of(&it);
                ctx.self = define(DefKind::SelfParam, names_->intern("self"), {}, nullptr, sid);
                scopes_.push_back(fields_[sid]);
                expr(*st.invariant, ctx);
                pop();
            }
            pop();
            return;
        }
        case ast::ItemKind::Enum: {
            const auto& en = as<ast::EnumItem>(it);
            type_params(en.type_params, en.const_params, ctx);
            bounds(en.bounds, ctx);
            for (const ast::Variant& v : en.variants) {
                for (const ast::Type* t : v.payload) {
                    type(*t, ctx);
                }
            }
            pop();
            return;
        }
        case ast::ItemKind::Alias: {
            const auto& al = as<ast::AliasItem>(it);
            type(*al.type, ctx);
            if (al.where != nullptr) {
                ctx.self = define(DefKind::SelfParam, names_->intern("self"), {}, nullptr,
                                  out_.decl_of(&it));
                expr(*al.where, ctx);
            }
            return;
        }
        case ast::ItemKind::Impl: {
            const auto& im = as<ast::ImplItem>(it);
            if (!im.trait_path.empty()) {
                resolve_path(&im, im.trait_path, ctx);
            }
            type_params(im.type_params, im.const_params, ctx);
            bounds(im.bounds, ctx);
            type(*im.type, ctx);
            self_type(it); // `Self` is the impl's type (KEEL-028)
            for (const ast::Item* member : im.items) {
                Ctx mctx;
                mctx.quiet = ctx.quiet;
                resolve_item(*member, mctx, true);
            }
            pop();
            pop();
            return;
        }
        case ast::ItemKind::Trait: {
            self_type(it); // `Self` is the type that implements it (KEEL-028)
            for (const ast::Item* member : as<ast::TraitItem>(it).items) {
                Ctx mctx;
                mctx.quiet = ctx.quiet;
                resolve_item(*member, mctx, true);
            }
            pop();
            return;
        }
        case ast::ItemKind::Test:
            ctx.in_test = true;
            expr(*as<ast::TestItem>(it).body, ctx);
            return;
        }
    }

    // A generic's bounds name traits (keel-generics(7) BOUNDS, KEEL-028).
    void bounds(std::span<const ast::TypeBound> bs, const Ctx& ctx) {
        for (const ast::TypeBound& b : bs) {
            resolve_path(&b, std::span<const ast::Ident>(&b.name, 1), ctx);
        }
    }

    // `Self` in a trait or impl: a scope of its own, popped by the caller.
    void self_type(const ast::Item& in) {
        push();
        const DefId id =
            define(DefKind::SelfType, names_->intern("Self"), {}, nullptr, out_.decl_of(&in));
        out_.self_types[id] = &in;
        scopes_.back().emplace_back(names_->intern("Self"), id);
    }

    // A generic's type parameters, and which of them are const parameters (`const N: usize`,
    // KEEL-125): a scope of their own, popped by the caller (keel-generics(7)).
    void type_params(std::span<const ast::Ident> ps, std::span<const ast::ConstParam> consts,
                     const Ctx& ctx) {
        for (const ast::ConstParam& c : consts) {
            type(*c.type, ctx); // outside the scope: `const N: N` is not N
        }
        push();
        Scope seen;
        for (std::size_t i = 0; i < ps.size(); ++i) {
            const ast::Ident& p = ps[i];
            const bool is_const =
                std::any_of(consts.begin(), consts.end(),
                            [&](const ast::ConstParam& c) { return c.index == i; });
            const DefId id =
                define(is_const ? DefKind::ConstParam : DefKind::TypeParam, p.name, p.span, &p);
            bind(seen, p.name, id, ctx);
            scopes_.back().emplace_back(p.name, id);
        }
    }

    void fn(const ast::FnItem& f, Ctx ctx, bool in_impl) {
        type_params(f.type_params, f.const_params, ctx);
        bounds(f.bounds, ctx);
        params_.clear();
        params(f.params, in_impl, ctx, ctx.self);
        if (f.ret != nullptr) {
            type(*f.ret, ctx);
        }
        for (const ast::Contract& c : f.contracts) {
            Ctx cc = ctx;
            cc.result_ok = cc.old_ok = c.kind == ast::ContractKind::Ensures;
            expr(*c.expr, cc);
        }
        if (f.body != nullptr) { // a trait's method is a signature (KEEL-028)
            expr(*f.body, ctx);
        }
        pop();
        pop(); // the type parameters
        params_.clear();
    }

    void law(const ast::LawItem& l, Ctx ctx) {
        params_.clear();
        params(l.params, false, ctx, ctx.self);
        expr(*l.rule, ctx);
        if (l.proof != nullptr) {
            expr(*l.proof, ctx);
        }
        pop();
        params_.clear();
    }

    // ---- Types

    void type(const ast::Type& t, const Ctx& ctx) {
        switch (t.kind) {
        case ast::TypeKind::Named: {
            const auto& n = as<ast::NamedType>(t);
            resolve_path(&t, n.path, ctx);
            for (const ast::Type* a : n.args) {
                type(*a, ctx);
            }
            return;
        }
        case ast::TypeKind::Ref:
            type(*as<ast::RefType>(t).inner, ctx);
            return;
        case ast::TypeKind::Ptr:
            type(*as<ast::PtrType>(t).inner, ctx);
            return;
        case ast::TypeKind::Array: {
            const auto& a = as<ast::ArrayType>(t);
            type(*a.elem, ctx);
            expr(*a.len, ctx);
            return;
        }
        case ast::TypeKind::Slice:
            type(*as<ast::SliceType>(t).elem, ctx);
            return;
        case ast::TypeKind::Never:
        case ast::TypeKind::Unit:
        case ast::TypeKind::Error:
        case ast::TypeKind::ConstArg: // a literal: nothing to resolve
            return;
        }
    }

    // ---- Statements

    void stmt(const ast::Stmt& s, const Ctx& ctx) {
        switch (s.kind) {
        case ast::StmtKind::Let: {
            const auto& l = as<ast::LetStmt>(s);
            if (l.type != nullptr) {
                type(*l.type, ctx);
            }
            expr(*l.init, ctx); // before the name exists: `let x = x` reads an outer x
            local(l.name, &s, ctx, l.is_ghost);
            return;
        }
        case ast::StmtKind::Var: {
            const auto& v = as<ast::VarStmt>(s);
            if (v.type != nullptr) {
                type(*v.type, ctx);
            }
            expr(*v.init, ctx);
            local(v.name, &s, ctx, false, true);
            return;
        }
        case ast::StmtKind::Assign: {
            const auto& a = as<ast::AssignStmt>(s);
            expr(*a.place, ctx);
            expr(*a.value, ctx);
            return;
        }
        case ast::StmtKind::Expr:
            expr(*as<ast::ExprStmt>(s).expr, ctx);
            return;
        case ast::StmtKind::Return:
            if (const ast::Expr* v = as<ast::ReturnStmt>(s).value) {
                expr(*v, ctx);
            }
            return;
        case ast::StmtKind::Assert:
            expr(*as<ast::AssertStmt>(s).cond, ctx);
            return;
        case ast::StmtKind::Assume:
            expr(*as<ast::AssumeStmt>(s).cond, ctx);
            return;
        case ast::StmtKind::Trusted:
            expr(*as<ast::TrustedStmt>(s).body, ctx);
            return;
        case ast::StmtKind::While: {
            const auto& w = as<ast::WhileStmt>(s);
            expr(*w.cond, ctx);
            clauses(w.clauses, ctx);
            expr(*w.body, ctx);
            return;
        }
        case ast::StmtKind::For: {
            const auto& f = as<ast::ForStmt>(s);
            expr(*f.range, ctx); // the range cannot see the loop variable
            push();
            local(f.var, &s, ctx);
            clauses(f.clauses, ctx);
            if (f.body != nullptr) { // a trait's method is a signature (KEEL-028)
                expr(*f.body, ctx);
            }
            pop();
            return;
        }
        case ast::StmtKind::Reveal:
            resolve_path(&s, as<ast::RevealStmt>(s).path, ctx);
            return;
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::Error:
            return;
        }
    }

    void clauses(std::span<const ast::LoopClause> cs, Ctx ctx) {
        for (const ast::LoopClause& c : cs) {
            ctx.old_ok = c.kind == ast::LoopClauseKind::Invariant;
            expr(*c.expr, ctx);
        }
    }

    // ---- Expressions

    void expr(const ast::Expr& e, const Ctx& ctx) {
        switch (e.kind) {
        case ast::ExprKind::Int:
        case ast::ExprKind::Str:
        case ast::ExprKind::Byte:
        case ast::ExprKind::Bool:
        case ast::ExprKind::Error:
            return;
        case ast::ExprKind::Name: {
            const ast::Ident name{as<ast::NameExpr>(e).name, e.span};
            resolve_path(&e, std::span<const ast::Ident>(&name, 1), ctx);
            return;
        }
        case ast::ExprKind::Result:
            if (!ctx.result_ok) {
                report(Code::N0006, e.span, "`result` outside `ensures`", ctx);
            }
            return;
        case ast::ExprKind::SelfValue:
            if (ctx.self.valid()) {
                out_.uses[&e] = Use{ctx.self, false, e.span};
            } else {
                report(Code::N0007, e.span, "`self` outside a method", ctx);
            }
            return;
        case ast::ExprKind::Paren:
            expr(*as<ast::ParenExpr>(e).inner, ctx);
            return;
        case ast::ExprKind::Block:
            block(as<ast::BlockExpr>(e), ctx);
            return;
        case ast::ExprKind::If: {
            const auto& i = as<ast::IfExpr>(e);
            expr(*i.cond, ctx);
            expr(*i.then, ctx);
            if (i.otherwise != nullptr) {
                expr(*i.otherwise, ctx);
            }
            return;
        }
        case ast::ExprKind::Unary:
            expr(*as<ast::UnaryExpr>(e).operand, ctx);
            return;
        case ast::ExprKind::Cast: {
            const auto& c = as<ast::CastExpr>(e);
            expr(*c.value, ctx);
            type(*c.type, ctx);
            return;
        }
        case ast::ExprKind::Binary: {
            const auto& b = as<ast::BinaryExpr>(e);
            expr(*b.lhs, ctx);
            expr(*b.rhs, ctx);
            return;
        }
        case ast::ExprKind::Chain:
            for (const ast::Expr* x : as<ast::ChainExpr>(e).operands) {
                expr(*x, ctx);
            }
            return;
        case ast::ExprKind::Call: {
            const auto& c = as<ast::CallExpr>(e);
            expr(*c.callee, ctx);
            for (const ast::Type* t : c.type_args) {
                type(*t, ctx);
            }
            for (const ast::Expr* a : c.args) {
                expr(*a, ctx);
            }
            return;
        }
        case ast::ExprKind::Field:
            field(as<ast::FieldExpr>(e), ctx);
            return;
        case ast::ExprKind::Index: {
            const auto& i = as<ast::IndexExpr>(e);
            expr(*i.base, ctx);
            expr(*i.index, ctx);
            return;
        }
        case ast::ExprKind::Try:
            expr(*as<ast::TryExpr>(e).inner, ctx);
            return;
        case ast::ExprKind::Array:
            for (const ast::Expr* x : as<ast::ArrayExpr>(e).elems) {
                expr(*x, ctx);
            }
            return;
        case ast::ExprKind::Repeat: {
            const auto& r = as<ast::RepeatExpr>(e);
            expr(*r.value, ctx);
            expr(*r.count, ctx);
            return;
        }
        case ast::ExprKind::Asm: // its operands' values and places (keel-trusted(7))
            for (const ast::AsmOperand& op : as<ast::AsmExpr>(e).operands) {
                if (op.value != nullptr) {
                    expr(*op.value, ctx);
                }
            }
            return;
        case ast::ExprKind::Old:
            if (!ctx.old_ok) {
                report(Code::N0005, e.span, "`old` outside a postcondition or loop invariant", ctx);
            }
            expr(*as<ast::OldExpr>(e).inner, ctx);
            return;
        case ast::ExprKind::Quant:
            quantifier(as<ast::QuantExpr>(e), ctx);
            return;
        case ast::ExprKind::StructLit: {
            const auto& sl = as<ast::StructLitExpr>(e);
            resolve_path(&e, sl.path, ctx);
            for (const ast::FieldInit& f : sl.fields) {
                expr(*f.value, ctx); // field names belong to the type checker
            }
            return;
        }
        case ast::ExprKind::Match:
            match(as<ast::MatchExpr>(e), ctx);
            return;
        }
    }

    // `State.Open` names a variant, and `geom.area` an item of an imported module (`geom.Shape.
    // Circle` a variant of one); `io.println` and `p.x` resolve only their base here.
    void field(const ast::FieldExpr& f, const Ctx& ctx) {
        expr(*f.base, ctx);
        if (f.base->kind != ast::ExprKind::Name && f.base->kind != ast::ExprKind::Field) {
            return;
        }
        const Use* base = out_.use_of(f.base);
        if (base != nullptr && base->def.valid()) {
            if (const auto m = module_of_.find(base->def); m != module_of_.end()) {
                if (const auto item = member(m->second, f.field, ctx)) {
                    out_.uses[&f] = Use{*item, false, f.field.span};
                }
                return;
            }
        }
        if (base != nullptr && base->def.valid() && out_.defs[base->def].kind == DefKind::Enum) {
            if (const auto v = variant(base->def, f.field, ctx)) {
                out_.uses[&f] = Use{*v, false, f.field.span};
            }
        }
    }

    void block(const ast::BlockExpr& b, const Ctx& ctx) {
        push();
        for (const ast::Stmt* s : b.stmts) {
            stmt(*s, ctx);
        }
        if (b.tail != nullptr) {
            expr(*b.tail, ctx);
        }
        pop();
    }

    void quantifier(const ast::QuantExpr& q, const Ctx& ctx) {
        if (q.range != nullptr) {
            expr(*q.range, ctx); // the range cannot see the variable
        }
        push();
        if (q.range != nullptr) {
            local(q.var, &q, ctx);
        }
        for (const ast::Param& p : q.typed) {
            type(*p.type, ctx);
            local(p.name, &p, ctx);
        }
        if (q.trigger != nullptr) {
            expr(*q.trigger, ctx);
        }
        expr(*q.body, ctx);
        pop();
    }

    void match(const ast::MatchExpr& m, const Ctx& ctx) {
        expr(*m.subject, ctx);
        for (const ast::Arm& a : m.arms) {
            push();
            pattern_names_.clear();
            in_pattern_ = true;
            pattern(*a.pattern, ctx);
            in_pattern_ = false;
            if (a.guard != nullptr) {
                expr(*a.guard, ctx);
            }
            expr(*a.body, ctx);
            pop();
        }
    }

    // ---- Patterns: a bare name refers to a variant or const if it names one, else binds.

    void pattern(const ast::Pattern& p, const Ctx& ctx) {
        switch (p.kind) {
        case ast::PatternKind::Error:
        case ast::PatternKind::Wildcard:
        case ast::PatternKind::Literal:
        case ast::PatternKind::Range:
            return;
        case ast::PatternKind::Binding: {
            const ast::Ident& name = as<ast::BindingPattern>(p).name;
            if (const auto found = lookup(name.name, ctx)) {
                if (!found->valid()) {
                    out_.uses[&p] = Use{DefId{}, false, name.span};
                    return;
                }
                const DefKind k = out_.defs[*found].kind;
                if (k == DefKind::Variant || k == DefKind::Const) {
                    out_.uses[&p] = Use{*found, false, name.span};
                    return;
                }
            } else if (variant_names_.contains(name.name)) {
                out_.uses[&p] = Use{DefId{}, true, name.span};
                return;
            }
            local(name, &p, ctx);
            return;
        }
        case ast::PatternKind::Path:
            resolve_path(&p, as<ast::PathPattern>(p).path, ctx);
            return;
        case ast::PatternKind::Tuple: {
            const auto& t = as<ast::TuplePattern>(p);
            resolve_path(&p, t.path, ctx);
            for (const ast::Pattern* e : t.elems) {
                pattern(*e, ctx);
            }
            return;
        }
        case ast::PatternKind::Struct: {
            const auto& st = as<ast::StructPattern>(p);
            resolve_path(&p, st.path, ctx);
            for (const ast::FieldPattern& f : st.fields) {
                if (f.pattern != nullptr) {
                    pattern(*f.pattern, ctx);
                } else {
                    local(f.name, &f, ctx); // `Point { x }` binds x
                }
            }
            return;
        }
        }
    }

    Interner* names_;
    DiagSink* diags_;
    Resolution out_;
    Scope universe_;            // prelude and built-in names
    Scope module_;              // items and imports
    Scope params_;              // the current function's or law's parameters (for W0003)
    std::vector<Scope> scopes_; // parameters, then blocks, innermost last
    std::unordered_map<DefId, Scope> variants_;     // each enum's variants
    std::unordered_map<DefId, Scope> fields_;       // each struct's fields
    std::unordered_map<Symbol, int> variant_names_; // how many enums in scope have this variant
    DefId expect_;
    std::unordered_set<Symbol> ambiguous_; // defined twice at module level
    Scope pattern_names_; // the bindings of the pattern being resolved (N0002 on a repeat)
    bool in_pattern_ = false;
    bool lost_item_ = false; // an item was lost to a syntax error: no N0001 (it may define them)

    // KEEL-025: each module's own state while another one is current, the current one's index,
    // which module each `use a.b` names, and where each import was first written.
    struct UnitState {
        const ast::Module* module = nullptr;
        Scope scope;
        std::unordered_set<Symbol> ambiguous;
        bool lost = false;
    };
    std::vector<UnitState> units_;
    std::uint32_t cur_ = 0;
    std::unordered_map<DefId, std::uint32_t> module_of_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Span> import_spans_;
};
// NOLINTEND(misc-no-recursion)

} // namespace

Resolution resolve(std::span<const Unit> units, Interner& names, DiagSink& diags) {
    return Resolver(names, diags).run(units);
}

Resolution resolve(const ast::Module& module, Interner& names, DiagSink& diags) {
    const std::array<Unit, 1> one{Unit{"", &module}};
    return Resolver(names, diags).run(one);
}

} // namespace keel::resolve
