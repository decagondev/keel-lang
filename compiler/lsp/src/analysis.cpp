// One compilation of a project and the queries on it (keel-lsp(1), KEEL-102).
#include "analysis.h"

#include "keel/doc.h"
#include "keel/lex.h"

#include <algorithm>
#include <chrono>
#include <ranges>
#include <set>
#include <tuple>

namespace keel::lsp {

namespace {

using resolve::DefId;
using resolve::DefKind;

// The struct or enum a value of type `id` is, through references and refinements.
std::optional<DefId> adt_of(const hir::TypeTable& types, hir::TypeId id) {
    for (int guard = 0; guard < 64 && id.valid() && id.raw() < types.size(); ++guard) {
        const hir::Type& t = types[id];
        if (t.kind == hir::TypeKind::Adt) {
            return t.def;
        }
        if (t.kind == hir::TypeKind::Ref && !t.params.empty()) {
            id = t.params[0];
        } else if (t.kind == hir::TypeKind::Refined) {
            id = types.base(id);
        } else {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// The type table typing's TypeIds index: lowering moves it into the HIR. Null when lowering took
// it and then failed.
const hir::TypeTable* type_table(const driver::CompilerContext& ctx) {
    if (ctx.hir) {
        return &ctx.hir->types;
    }
    const bool lowered = std::any_of(ctx.timings.begin(), ctx.timings.end(),
                                     [](const driver::PassTiming& t) { return t.pass == "lower"; });
    return ctx.typing && !lowered ? &ctx.typing->types : nullptr;
}

// Builds Analysis::occurrences from what the passes recorded (docs/architecture/12-tooling.md §3).
class Indexer {
  public:
    Indexer(const driver::CompilerContext& ctx, const resolve::Resolution& r,
            std::vector<Occurrence>& out)
        : ctx_(&ctx), r_(&r), out_(&out) {}

    void run() {
        uses();
        declarations();
        use_lists();
        if (ctx_->typing) {
            fields_by_name();
            methods(*ctx_->typing);
            typed(*ctx_->typing);
        }
        const auto key = [](const Occurrence& o) {
            return std::tuple(o.span.file, o.span.lo, o.span.hi, o.def);
        };
        std::sort(out_->begin(), out_->end(),
                  [&](const Occurrence& x, const Occurrence& y) { return key(x) < key(y); });
        out_->erase(
            std::unique(out_->begin(), out_->end(),
                        [&](const Occurrence& x, const Occurrence& y) { return key(x) == key(y); }),
            out_->end());
    }

  private:
    // The resolver's uses; a bare variant's, which the checker picked, through typing's targets.
    void uses() {
        for (const auto& [node, use] : r_->uses) {
            DefId d = use.def;
            if (use.deferred && ctx_->typing) {
                const auto it = ctx_->typing->targets.find(node);
                d = it != ctx_->typing->targets.end() ? it->second : d;
            }
            if (d.valid() && r_->defs[d].name.valid()) {
                out_->push_back({use.span, d});
            }
        }
    }

    // Each declaration's own name; `_` declares nothing a name could refer to.
    void declarations() {
        const std::span<const resolve::Def> defs = r_->defs.all();
        for (std::size_t i = 0; i < defs.size(); ++i) {
            const resolve::Def& d = defs[i];
            if (d.name.valid() && d.span.file.valid() && d.span.hi > d.span.lo) {
                out_->push_back({d.span, DefId(static_cast<DefId::Raw>(i))});
            }
        }
    }

    // Each name in `use a.b.{x, y}`: the top-level item `x` of module `a.b` (keel-modules(7)).
    void use_lists() {
        for (const driver::CompilerContext::Unit& u : ctx_->units) {
            for (const ast::Item* it :
                 u.module != nullptr ? u.module->items : std::span<const ast::Item* const>()) {
                if (it->kind == ast::ItemKind::Use && ast::as<ast::UseItem>(*it).braces) {
                    use_list(ast::as<ast::UseItem>(*it));
                }
            }
        }
    }

    void use_list(const ast::UseItem& use) {
        std::string module;
        for (const ast::Ident& seg : use.path) {
            module += (module.empty() ? "" : ".") + std::string(ctx_->names.str(seg.name));
        }
        const auto m = std::find(r_->modules.begin(), r_->modules.end(), module);
        if (m == r_->modules.end()) {
            return;
        }
        const auto index = static_cast<std::uint32_t>(m - r_->modules.begin());
        for (const ast::Ident& name : use.names) {
            for (const DefId d : r_->items) { // top-level items: not methods, not locals
                if (r_->defs[d].module == index && r_->defs[d].name == name.name) {
                    out_->push_back({name.span, d});
                }
            }
        }
    }

    void fields_by_name() {
        const std::span<const resolve::Def> defs = r_->defs.all();
        for (std::size_t i = 0; i < defs.size(); ++i) {
            if (defs[i].kind == DefKind::Field) {
                fields_.emplace(std::pair(defs[i].parent, defs[i].name),
                                DefId(static_cast<DefId::Raw>(i)));
            }
        }
    }

    void field(std::optional<DefId> adt, const ast::Ident& name) {
        if (adt) {
            if (const auto it = fields_.find({*adt, name.name}); it != fields_.end()) {
                out_->push_back({name.span, it->second});
            }
        }
    }

    // Each method call's name: `r.push(x)`'s `push`.
    void methods(const types::Typing& t) {
        for (const auto& [call, m] : t.methods) {
            const auto& c = ast::as<ast::CallExpr>(*call);
            if (c.callee != nullptr && c.callee->kind == ast::ExprKind::Field) {
                out_->push_back({ast::as<ast::FieldExpr>(*c.callee).field.span, m.method});
                callees_.insert(c.callee);
            }
        }
    }

    // `Ring.new` and `Shape.Circle` (typing's targets), field accesses by their base's type, and
    // a struct literal's field names.
    void typed(const types::Typing& t) {
        const hir::TypeTable* types = type_table(*ctx_);
        for (const auto& [e, type] : t.exprs) {
            if (e->kind == ast::ExprKind::Field && !callees_.contains(e)) {
                const auto& f = ast::as<ast::FieldExpr>(*e);
                const auto target = t.targets.find(e);
                const auto base = f.base != nullptr ? t.exprs.find(f.base) : t.exprs.end();
                if (target != t.targets.end()) {
                    out_->push_back({f.field.span, target->second});
                } else if (types != nullptr && base != t.exprs.end()) {
                    field(adt_of(*types, base->second), f.field);
                }
            } else if (e->kind == ast::ExprKind::StructLit && types != nullptr) {
                const std::optional<DefId> adt = adt_of(*types, type);
                for (const ast::FieldInit& init : ast::as<ast::StructLitExpr>(*e).fields) {
                    field(adt, init.name);
                }
            }
        }
    }

    const driver::CompilerContext* ctx_;
    const resolve::Resolution* r_;
    std::vector<Occurrence>* out_;
    std::map<std::pair<DefId, Symbol>, DefId> fields_; // (struct, name) -> the field
    std::set<const ast::Expr*> callees_;               // a method call's `x.m`: not a field
};

std::string text_of(const driver::CompilerContext& ctx, Span s) {
    if (!s.file.valid()) {
        return {};
    }
    return std::string(ctx.sources.text(s.file).substr(s.lo, s.len()));
}

} // namespace

// ---- Analysis

std::optional<FileId> Analysis::file(const std::string& path) const {
    for (std::size_t i = 0; i < ctx.sources.file_count(); ++i) {
        const FileId f(static_cast<FileId::Raw>(i));
        if (ctx.sources.path(f) == path) {
            return f;
        }
    }
    return std::nullopt;
}

const Occurrence* Analysis::at(FileId file, std::uint32_t offset) const {
    const Occurrence* best = nullptr;
    for (const Occurrence& o : occurrences) {
        if (o.span.file == file && o.span.lo <= offset && offset <= o.span.hi &&
            (best == nullptr || o.span.len() < best->span.len())) {
            best = &o;
        }
    }
    return best;
}

bool Analysis::front_end_clean() const {
    return load_error.empty() && result != driver::PipelineResult::InternalError &&
           front_errors == 0;
}

bool own_file(std::string_view path) {
    return path.starts_with('/');
}

std::unique_ptr<Analysis> analyze(const driver::Project& project, const driver::OpenText& open,
                                  const driver::Toolchain& tools, const proof::Options* prove) {
    auto a = std::make_unique<Analysis>();
    if (!driver::load_project(project, open, a->ctx, a->load_error)) {
        return a;
    }
    a->result = tools.check_pipeline().run(a->ctx, driver::Stage::Own);
    a->front_errors = a->ctx.diags.error_count();
    if (const std::optional<resolve::Resolution>& r = a->ctx.resolution; r) {
        Indexer(a->ctx, *r, a->occurrences).run();
    }
    if (prove != nullptr && a->front_end_clean()) {
        driver::Pipeline p;
        p.add(driver::make_prove_pass(driver::solver_for(project.solver, tools).make, *prove,
                                      /*own_only=*/true)); // std's own: proven by keel prove
        a->result = p.run(a->ctx, driver::Stage::Prove);
    }
    return a;
}

// ---- Definition and hover

std::optional<Span> definition(const Analysis& a, DefId def) {
    if (!a.ctx.resolution || def.raw() >= a.ctx.resolution->defs.size()) {
        return std::nullopt;
    }
    const resolve::Def& d = a.ctx.resolution->defs[def];
    if (!d.span.file.valid() || !own_file(a.ctx.sources.path(d.span.file))) {
        return std::nullopt;
    }
    return d.span;
}

namespace {

bool is_item(DefKind k) {
    switch (k) {
    case DefKind::Fn:
    case DefKind::SpecFn:
    case DefKind::Lemma:
    case DefKind::Law:
    case DefKind::Struct:
    case DefKind::Enum:
    case DefKind::Alias:
    case DefKind::Trait:
    case DefKind::Const:
        return true;
    case DefKind::Variant:
    case DefKind::Test:
    case DefKind::Import:
    case DefKind::Param:
    case DefKind::SelfParam:
    case DefKind::Local:
    case DefKind::Field:
    case DefKind::BuiltinType:
    case DefKind::BuiltinFn:
    case DefKind::TypeParam:
    case DefKind::ConstParam:
    case DefKind::SelfType:
        return false;
    }
    return false;
}

std::string fenced(const std::string& code) {
    return "```keel\n" + code + "\n```";
}

} // namespace

std::string hover(const Analysis& a, DefId def) {
    const driver::CompilerContext& ctx = a.ctx;
    if (!ctx.resolution) {
        return {};
    }
    const resolve::Resolution& r = *ctx.resolution;
    const resolve::Def& d = r.defs[def];
    const std::string name(ctx.names.str(d.name));
    if (is_item(d.kind) && d.decl != nullptr) {
        const auto& item = *static_cast<const ast::Item*>(d.decl);
        std::string out = ast::has_errors(item, ctx.names)
                              ? fenced(std::string(resolve::kind_name(d.kind)) + " " + name)
                              : fenced(doc::declaration(item, ctx.names));
        std::string c = doc::comment(item, ctx.sources);
        while (!c.empty() && (c.back() == '\n' || c.back() == ' ')) {
            c.pop_back();
        }
        if (!c.empty()) {
            out += "\n\n" + c;
        }
        return out;
    }
    if (d.kind == DefKind::Variant && d.decl != nullptr) {
        const auto& v = *static_cast<const ast::Variant*>(d.decl);
        const std::string owner =
            d.parent.valid() ? std::string(ctx.names.str(r.defs[d.parent].name)) : "";
        return fenced((owner.empty() ? "" : owner + ".") + text_of(ctx, v.span));
    }
    const hir::TypeTable* types = type_table(ctx);
    if (ctx.typing && types != nullptr) {
        if (const auto it = ctx.typing->defs.find(def); it != ctx.typing->defs.end()) {
            return fenced(name + ": " + types->name(it->second));
        }
    }
    return fenced(std::string(resolve::kind_name(d.kind)) + " " + name);
}

// ---- Rename

std::optional<std::string> cannot_rename(const Analysis& a, DefId def) {
    if (!a.ctx.resolution) {
        return "the file was not compiled";
    }
    const resolve::Def& d = a.ctx.resolution->defs[def];
    const std::string name(a.ctx.names.str(d.name));
    if (d.kind == DefKind::BuiltinType || d.kind == DefKind::BuiltinFn) {
        return "`" + name + "` is built in, so it cannot be renamed";
    }
    if (d.kind == DefKind::SelfParam || d.kind == DefKind::SelfType) {
        return "`" + name + "` is a keyword, so it cannot be renamed";
    }
    if (d.kind == DefKind::Import) {
        return "`" + name + "` comes from a `use`: rename it where it is declared";
    }
    if (d.kind == DefKind::Test) {
        return "a test's name is a string: edit it instead";
    }
    if (!definition(a, def)) {
        return "`" + name + "` is std's, so it cannot be renamed here";
    }
    return std::nullopt;
}

namespace {

// Where an offset of `path` moves to after `edits` (sorted, not overlapping).
std::uint32_t shifted(const FileEdits& edits, const std::string& path, std::uint32_t at) {
    const auto it = edits.find(path);
    if (it == edits.end()) {
        return at;
    }
    std::int64_t delta = 0;
    for (const Edit& e : it->second) {
        if (e.lo < at) {
            delta += static_cast<std::int64_t>(e.text.size()) - (e.hi - e.lo);
        }
    }
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(at) + delta);
}

// Each name of the project's own files and what it names, in terms of the renamed text: the
// place of the name, and the place of its definition's name (or, outside the project's files,
// what it is).
using Binding = std::tuple<std::string, std::uint32_t, std::string, std::uint32_t>;

std::vector<Binding> bindings(const Analysis& a, const FileEdits& edits) {
    const driver::CompilerContext& ctx = a.ctx;
    std::vector<Binding> out;
    if (!ctx.resolution) {
        return out;
    }
    for (const Occurrence& o : a.occurrences) {
        const std::string path(ctx.sources.path(o.span.file));
        if (!own_file(path)) {
            continue;
        }
        const resolve::Def& d = ctx.resolution->defs[o.def];
        std::string to;
        std::uint32_t to_at = 0;
        if (d.span.file.valid()) {
            to = ctx.sources.path(d.span.file);
            to_at = own_file(to) ? shifted(edits, to, d.span.lo) : d.span.lo;
        } else {
            to = std::string(resolve::kind_name(d.kind)) + " " + std::string(ctx.names.str(d.name));
        }
        out.emplace_back(path, shifted(edits, path, o.span.lo), std::move(to), to_at);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::map<Code, std::size_t> error_codes(const driver::CompilerContext& ctx) {
    std::map<Code, std::size_t> n;
    for (const Diagnostic& d : ctx.diags.sorted()) {
        if (d.severity == Severity::Error) {
            ++n[d.code];
        }
    }
    return n;
}

std::optional<std::string> name_problem(const std::string& name) {
    Interner names;
    CollectingSink sink;
    const std::vector<lex::Token> tokens = lex::lex(FileId(0), name, names, sink);
    if (lex::keyword(name)) {
        return "`" + name + "` is a keyword";
    }
    if (sink.error_count() != 0 || tokens.size() != 2 || tokens[0].kind != lex::Kind::Ident ||
        tokens[0].span.lo != 0 || tokens[0].span.hi != name.size()) {
        return "`" + name + "` is not a name (keel-lexical(7))";
    }
    return std::nullopt;
}

// Every name of `def` in the project's own files, as edits to `name`, sorted, one per place.
FileEdits edits_for(const Analysis& a, DefId def, const std::string& old, const std::string& name) {
    const driver::CompilerContext& ctx = a.ctx;
    FileEdits edits;
    for (const Occurrence& o : a.occurrences) {
        const std::string path(ctx.sources.path(o.span.file));
        if (o.def == def && own_file(path) && text_of(ctx, o.span) == old) {
            edits[path].push_back({o.span.lo, o.span.hi, name});
        }
    }
    for (auto& [path, list] : edits) {
        std::sort(list.begin(), list.end(),
                  [](const Edit& x, const Edit& y) { return x.lo < y.lo; });
        list.erase(std::unique(list.begin(), list.end(),
                               [](const Edit& x, const Edit& y) { return x.lo == y.lo; }),
                   list.end());
    }
    return edits;
}

// The texts of the edited files, edited.
std::map<std::string, std::string> edited(const Analysis& a, const FileEdits& edits) {
    std::map<std::string, std::string> texts;
    for (const auto& [path, list] : edits) {
        const std::optional<FileId> f = a.file(path);
        if (!f) {
            continue;
        }
        std::string text(a.ctx.sources.text(*f));
        for (const Edit& e : std::ranges::reverse_view(list)) {
            text.replace(e.lo, e.hi - e.lo, e.text);
        }
        texts.emplace(path, std::move(text));
    }
    return texts;
}

// The first error `after` has that `before` did not (counted by code), if any.
const Diagnostic* new_error(const driver::CompilerContext& before,
                            const std::vector<Diagnostic>& after) {
    const std::map<Code, std::size_t> had = error_codes(before);
    std::map<Code, std::size_t> seen;
    for (const Diagnostic& d : after) { // in place order, as keel check prints
        if (d.severity != Severity::Error) {
            continue;
        }
        const auto h = had.find(d.code);
        if (++seen[d.code] > (h == had.end() ? 0 : h->second)) {
            return &d;
        }
    }
    return nullptr;
}

} // namespace

std::variant<FileEdits, std::string> rename(const Analysis& a, DefId def, const std::string& name,
                                            const driver::Project& project,
                                            const driver::OpenText& open,
                                            const driver::Toolchain& tools) {
    if (std::optional<std::string> why = cannot_rename(a, def)) {
        return *why;
    }
    if (std::optional<std::string> why = name_problem(name)) {
        return *why;
    }
    const driver::CompilerContext& ctx = a.ctx;
    if (!ctx.resolution) {
        return std::string("the file was not compiled");
    }
    const std::string old(ctx.names.str(ctx.resolution->defs[def].name));
    if (old == name) {
        return FileEdits{};
    }
    FileEdits edits = edits_for(a, def, old, name);
    const std::map<std::string, std::string> texts = edited(a, edits);
    const driver::OpenText renamed = [&](const std::filesystem::path& p) -> const std::string* {
        if (const auto it = texts.find(p.string()); it != texts.end()) {
            return &it->second;
        }
        return open ? open(p) : nullptr;
    };
    const std::unique_ptr<Analysis> after = analyze(project, renamed, tools, nullptr);
    const std::string what = "renaming `" + old + "` to `" + name + "`";
    if (!after->load_error.empty() || after->result == driver::PipelineResult::InternalError) {
        return what + " cannot be checked: " +
               (after->load_error.empty() ? "the compiler failed" : after->load_error);
    }
    const std::vector<Diagnostic> after_diags = after->ctx.diags.sorted();
    if (const Diagnostic* d = new_error(ctx, after_diags)) {
        return what + " would cause " + std::string(code_name(d->code)) + ": " + d->message;
    }
    const std::vector<Binding> was = bindings(a, edits);
    const std::vector<Binding> now = bindings(*after, {});
    if (was != now) {
        const auto [w, n] = std::mismatch(was.begin(), was.end(), now.begin(), now.end());
        const Binding& at = n != now.end() ? *n : *w;
        const std::optional<FileId> f = after->file(std::get<0>(at));
        const std::uint32_t line = f ? after->ctx.sources.line_col(*f, std::get<1>(at)).line : 0;
        return what + " would change what a name refers to, at line " + std::to_string(line) +
               " of `" + std::get<0>(at) + "`";
    }
    return edits;
}

// ---- Proof status

namespace {

struct Owned {
    std::string name;
    const ast::Item* item = nullptr;
    bool trusted = false;
};

void provable(const driver::CompilerContext& ctx, const ast::Item& it, const std::string& prefix,
              std::vector<Owned>& out) {
    if (it.kind == ast::ItemKind::Fn) {
        const auto& f = ast::as<ast::FnItem>(it);
        const bool trusted = f.is_trusted || f.is_extern;
        if (f.body != nullptr || trusted) {
            out.push_back({prefix + std::string(ctx.names.str(f.name.name)), &it, trusted});
        }
    } else if (it.kind == ast::ItemKind::Law) {
        out.push_back(
            {prefix + std::string(ctx.names.str(ast::as<ast::LawItem>(it).name.name)), &it, false});
    }
}

std::vector<Owned> owned(const driver::CompilerContext& ctx, FileId file) {
    std::vector<Owned> out;
    for (const driver::CompilerContext::Unit& u : ctx.units) {
        if (u.file != file || u.module == nullptr) {
            continue;
        }
        for (const ast::Item* it : u.module->items) {
            if (it->kind == ast::ItemKind::Impl) {
                const auto& im = ast::as<ast::ImplItem>(*it);
                const std::string type = im.type != nullptr ? text_of(ctx, im.type->span) : "";
                for (const ast::Item* m : im.items) {
                    provable(ctx, *m, type + ".", out);
                }
            } else if (it->kind == ast::ItemKind::Trait) {
                const auto& tr = ast::as<ast::TraitItem>(*it);
                for (const ast::Item* m : tr.items) {
                    provable(ctx, *m, std::string(ctx.names.str(tr.name.name)) + ".", out);
                }
            } else {
                provable(ctx, *it, "", out);
            }
        }
    }
    return out;
}

} // namespace

namespace {

// A proven analysis's word on one item: its obligations' outcomes, by the item's span.
void proof_of(const driver::CompilerContext& ctx, const ast::Item& item, FnStatus& s) {
    const std::vector<vc::Obligation>& items = ctx.obligations->items;
    bool any = false;
    bool fresh = false;
    std::chrono::nanoseconds took{};
    for (std::size_t i = 0; i < items.size() && i < ctx.report.outcomes.size(); ++i) {
        if (!item.span.contains(items[i].span)) {
            continue;
        }
        any = true;
        const proof::Outcome& r = ctx.report.outcomes[i];
        took += r.time;
        if (r.status == proof::Status::Proven) {
            fresh = true;
        } else if (r.status != proof::Status::Cached) {
            s.codes.emplace_back(code_name(proof::code_for(items[i].kind)));
        }
    }
    s.ms = std::chrono::duration_cast<std::chrono::milliseconds>(took).count();
    if (!any) {
        s.status = Proof::Empty;
    } else if (!s.codes.empty()) {
        s.status = Proof::Failed;
    } else {
        s.status = fresh ? Proof::Proven : Proof::Cached;
    }
}

} // namespace

std::vector<FnStatus> statuses(const Analysis& a, FileId file, bool proven) {
    const driver::CompilerContext& ctx = a.ctx;
    std::vector<FnStatus> out;
    for (const Owned& o : owned(ctx, file)) {
        FnStatus s{
            .name = o.name, .span = o.item->span, .status = Proof::Proving, .ms = 0, .codes = {}};
        if (o.trusted) {
            s.status = Proof::Trusted;
        } else if (!a.front_end_clean() || (proven && !ctx.obligations)) {
            s.status = Proof::Blocked;
        } else if (proven) {
            proof_of(ctx, *o.item, s);
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::string lens_title(const FnStatus& s) {
    switch (s.status) {
    case Proof::Proving:
        return "proving…";
    case Proof::Proven:
        return "proven in " + std::to_string(s.ms) + " ms";
    case Proof::Cached:
        return "proven (cached)";
    case Proof::Empty:
        return "proven: nothing to prove";
    case Proof::Failed:
        return "failed: " + s.codes.front() +
               (s.codes.size() > 1 ? " (+" + std::to_string(s.codes.size() - 1) + ")" : "");
    case Proof::Trusted:
        return "trusted: not proven";
    case Proof::Blocked:
        return "not proven: fix the errors first";
    }
    return {};
}

std::string_view status_word(Proof p) {
    switch (p) {
    case Proof::Proving:
        return "proving";
    case Proof::Proven:
        return "proven";
    case Proof::Cached:
        return "cached";
    case Proof::Empty:
        return "empty";
    case Proof::Failed:
        return "failed";
    case Proof::Trusted:
        return "trusted";
    case Proof::Blocked:
        return "blocked";
    }
    return {};
}

} // namespace keel::lsp
