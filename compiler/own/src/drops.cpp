// Drop elaboration (KEEL-073; keel-ownership(7) DROP, docs/architecture/06-ownership.md section
// 12).
//
// Runs on an exec module after erasure, so only code that runs is in it. For each function it
// follows, in evaluation order, which owned values are there: a local, or a field path of one
// once a field has moved out, is Init, Uninit or Maybe (one path moved it, another did not). Then
// it rewrites the body:
//  - each way out of a scope (its end, `return`, `break`, `continue`) drops what the scope owns
//    and still holds, innermost scope first and each scope's locals in reverse order; a Maybe one
//    behind a flag (a bool local, true while the value is there);
//  - the value a block, a function or a `return` gives is computed into a local first, so it is
//    read before what it may read is dropped;
//  - `x = v` drops x's old value after computing v;
//  - a value made and not bound, where it is read as a place (`make().f`, `&make()`, `match
//    make()`), is a Temp, dropped at the end of its statement; `make()` as a statement and
//    `let _ = make()` are dropped there too;
//  - a match arm that binds a part that needs dropping takes the whole subject: the parts it
//    ignores with `_` are bound to hidden locals of the arm, dropped at its end.
// Two passes: the first finds which paths need a flag (and each loop's state at its head, by
// iterating to a fixpoint), the second rewrites with them. check_drops (dropcheck.cpp) checks the
// result independently, on KIR.
#include "keel/own.h"

#include <algorithm>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace keel::own {

// NOLINTBEGIN(misc-no-recursion): trees (HIR, states) as deep as the parser's limit (P0006)
namespace {

using hir::ExprKind;
using hir::StmtKind;
using hir::TypeId;
using hir::TypeKind;

enum class St : std::uint8_t { Uninit, Init, Maybe };

St either(St a, St b) {
    return a == b ? a : St::Maybe;
}

// What of a local is there: one state, or (once a field moved out) one per field.
struct Node {
    St st = St::Init;
    std::map<std::uint32_t, Node> kids; // split: each field of a struct
    friend bool operator==(const Node&, const Node&) = default;
};

using Path = std::vector<std::uint32_t>;
using Key = std::pair<hir::LocalId, Path>;

struct Flow {
    bool dead = false; // no path reaches here (after a return, a break, a call that never returns)
    std::map<hir::LocalId, Node> owned;
    friend bool operator==(const Flow&, const Flow&) = default;
};

struct Scope {
    std::vector<hir::LocalId> locals; // in declaration order
    bool temps = false;               // a statement's: its temporaries live here
};

struct Loop {
    std::size_t depth = 0; // scopes outside the loop's body
    Flow breaks{true, {}};
    Flow continues{true, {}};
};

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class Elaborator {
  public:
    explicit Elaborator(hir::Module& m) : m_(&m) {}

    void function(hir::Function& f) {
        if (f.body == nullptr || f.mode != hir::Mode::Exec) {
            return;
        }
        fn_ = &f;
        flagged_.clear();
        heads_.clear();
        for (int pass = 0; pass < 2; ++pass) {
            rewrite_ = pass == 1;
            flags_.clear();
            flow_ = Flow{};
            scopes_.clear();
            loops_.clear();
            const hir::Expr* body = function_body(f);
            if (rewrite_) {
                f.body = body;
            }
        }
        for (const auto& [key, flag] : flags_) {
            f.drop_flags.push_back({flag, key.first, key.second});
        }
    }

  private:
    // ---- Types

    [[nodiscard]] const hir::Type& ty(TypeId t) const { return m_->types[t]; }
    bool needs(TypeId t) {
        if (const auto it = needs_.find(t); it != needs_.end()) {
            return it->second;
        }
        const bool n = hir::needs_drop(*m_, t);
        needs_.emplace(t, n);
        return n;
    }
    [[nodiscard]] bool own_drop(TypeId t) const {
        const hir::Type& x = ty(m_->types.base(t));
        return x.kind == TypeKind::Adt && m_->adts.contains(x.def) &&
               m_->adts.at(x.def).drop.valid();
    }
    // The field types of a struct instance; empty for anything else.
    std::vector<TypeId> fields_of(TypeId t) {
        const hir::Type x = ty(m_->types.base(t)); // a copy: substitute interns
        std::vector<TypeId> out;
        if (x.kind != TypeKind::Adt || !m_->adts.contains(x.def) || m_->adts.at(x.def).is_enum) {
            return out;
        }
        const std::vector<hir::AdtField> fs = m_->adts.at(x.def).fields;
        for (const hir::AdtField& f : fs) {
            out.push_back(m_->types.substitute(f.type, x.params));
        }
        return out;
    }
    [[nodiscard]] bool unit(TypeId t) const {
        return ty(t).kind == TypeKind::Unit || ty(t).kind == TypeKind::Never;
    }

    // ---- States

    void split(Node& n, TypeId t) {
        if (!n.kids.empty()) {
            return;
        }
        const std::vector<TypeId> fs = fields_of(t);
        for (std::uint32_t i = 0; i < fs.size(); ++i) {
            n.kids[i] = Node{n.st, {}};
        }
    }
    static void normalize(Node& n) {
        if (n.kids.empty()) {
            return;
        }
        for (auto& [i, k] : n.kids) {
            normalize(k);
        }
        // Fields that are all there, or all gone, are one value again. Not fields that each may
        // or may not be: they depend on different paths, so each keeps its own flag.
        const St first = n.kids.begin()->second.st;
        const bool same =
            first != St::Maybe && std::all_of(n.kids.begin(), n.kids.end(), [&](const auto& kv) {
                return kv.second.kids.empty() && kv.second.st == first;
            });
        if (same) {
            n.st = first;
            n.kids.clear();
        }
    }
    Node join(Node a, Node b, TypeId t) {
        if (a.kids.empty() && b.kids.empty()) {
            return Node{either(a.st, b.st), {}};
        }
        split(a, t);
        split(b, t);
        const std::vector<TypeId> fs = fields_of(t);
        Node out{St::Init, {}};
        for (auto& [i, k] : a.kids) {
            out.kids[i] = join(k, b.kids[i], i < fs.size() ? fs[i] : t);
        }
        normalize(out);
        return out;
    }
    Flow join(const Flow& a, const Flow& b) {
        if (a.dead) {
            return b;
        }
        if (b.dead) {
            return a;
        }
        Flow out;
        for (const auto& [l, n] : a.owned) {
            const auto o = b.owned.find(l);
            const Node other = o != b.owned.end() ? o->second : Node{St::Uninit, {}};
            out.owned[l] = join(n, other, (*m_)[l].type);
        }
        for (const auto& [l, n] : b.owned) {
            if (!a.owned.contains(l)) {
                out.owned[l] = join(Node{St::Uninit, {}}, n, (*m_)[l].type);
            }
        }
        return out;
    }
    // Sets what is at `path` of `l` (and below it) to `st`.
    void set(hir::LocalId l, const Path& path, St st) {
        if (flow_.dead) {
            return;
        }
        Node* n = &flow_.owned[l];
        TypeId t = (*m_)[l].type;
        for (const std::uint32_t i : path) {
            split(*n, t);
            const std::vector<TypeId> fs = fields_of(t);
            n = &n->kids[i];
            t = i < fs.size() ? fs[i] : t;
        }
        *n = Node{st, {}};
        normalize(flow_.owned[l]);
    }

    // ---- Flags: a path dropped where it may or may not be there has one, true while it is

    hir::LocalId flag_of(const Key& k) {
        flagged_.insert(k);
        if (!rewrite_) {
            return {};
        }
        if (const auto it = flags_.find(k); it != flags_.end()) {
            return it->second;
        }
        const Span at = (*m_)[k.first].span;
        const hir::LocalId id = new_local(m_->types.boolean(), at, true);
        flags_.emplace(k, id);
        return id;
    }
    // The flags of `l` at `path` or below it.
    std::vector<std::pair<Key, hir::LocalId>> flags_under(hir::LocalId l, const Path& path) {
        std::vector<std::pair<Key, hir::LocalId>> out;
        if (!rewrite_) {
            return out;
        }
        for (const Key& k : flagged_) {
            if (k.first == l && k.second.size() >= path.size() &&
                std::equal(path.begin(), path.end(), k.second.begin())) {
                out.emplace_back(k, flag_of(k));
            }
        }
        return out;
    }
    const hir::Stmt* set_flag(hir::LocalId flag, bool value, Span span) {
        hir::Stmt& s = m_->stmt(StmtKind::Assign, span);
        s.place = local_expr(flag, span);
        s.value = boolean(value, span);
        return &s;
    }
    const hir::Stmt* let_flag(hir::LocalId flag, bool value, Span span) {
        hir::Stmt& s = m_->stmt(StmtKind::Let, span);
        s.local = flag;
        s.value = boolean(value, span);
        return &s;
    }
    // Flag statements for a path that has just become `there` (or not), and everything under it.
    void flags_now(hir::LocalId l, const Path& path, bool there, Span span,
                   std::vector<const hir::Stmt*>& out) {
        for (const auto& [k, flag] : flags_under(l, path)) {
            out.push_back(set_flag(flag, there, span));
        }
    }

    // ---- HIR building

    const hir::Expr* boolean(bool v, Span span) {
        hir::Expr& e = m_->expr(ExprKind::Bool, m_->types.boolean(), hir::Mode::Exec, span);
        e.value = v ? 1 : 0;
        return &e;
    }
    const hir::Expr* local_expr(hir::LocalId l, Span span) {
        hir::Expr& e = m_->expr(ExprKind::Local, (*m_)[l].type, hir::Mode::Exec, span);
        e.local = l;
        return &e;
    }
    hir::LocalId hidden(TypeId t, Span span) { return new_local(t, span, false); }
    // A local of the elaborator's own: no name, exec. Made in place in the module's locals.
    hir::LocalId new_local(TypeId t, Span span, bool is_mut) {
        hir::Local& l = m_->locals.emplace_back();
        l.type = t;
        l.mode = hir::Mode::Exec;
        l.is_mut = is_mut;
        l.span = span;
        return hir::LocalId(static_cast<hir::LocalId::Raw>(m_->locals.size() - 1));
    }
    const hir::Expr* block(std::vector<const hir::Stmt*> stmts, const hir::Expr* value, TypeId t,
                           Span span) {
        hir::Expr& b = m_->expr(ExprKind::Block, t, hir::Mode::Exec, span);
        b.stmts = std::move(stmts);
        if (value != nullptr) {
            b.kids = {value};
        }
        return &b;
    }
    // A place expression for `path` of local l: `l.f.g`.
    const hir::Expr* path_expr(hir::LocalId l, const Path& path, Span span) {
        const hir::Expr* e = local_expr(l, span);
        TypeId t = (*m_)[l].type;
        for (const std::uint32_t i : path) {
            const hir::Type x = ty(m_->types.base(t));
            const std::vector<TypeId> fs = fields_of(t);
            hir::Expr& f =
                m_->expr(ExprKind::Field, i < fs.size() ? fs[i] : t, hir::Mode::Exec, span);
            f.kids = {e};
            f.value = i;
            if (x.kind == TypeKind::Adt && m_->adts.contains(x.def) &&
                i < m_->adts.at(x.def).fields.size()) {
                f.def = m_->adts.at(x.def).fields[i].def;
                f.text = m_->adts.at(x.def).fields[i].name;
            }
            e = &f;
            t = f.type;
        }
        return e;
    }

    // ---- Drops

    // The drops of what `node` (local l at `path`, of type t) still holds.
    void drops(hir::LocalId l, const Path& path, const Node& node, TypeId t, Span span,
               std::vector<const hir::Stmt*>& out) {
        if (!needs(t)) {
            return;
        }
        if (!node.kids.empty()) {
            const std::vector<TypeId> fs = fields_of(t);
            for (const auto& [i, k] : node.kids) { // fields in declaration order
                Path p = path;
                p.push_back(i);
                drops(l, p, k, i < fs.size() ? fs[i] : t, span, out);
            }
            return;
        }
        if (node.st == St::Uninit) {
            return;
        }
        if (node.st == St::Maybe && !own_drop(t) && !fields_of(t).empty()) {
            // A struct is flagged field by field: a field may move on its own, so a flag for the
            // whole could not say what is left.
            const std::vector<TypeId> fs = fields_of(t);
            for (std::uint32_t i = 0; i < fs.size(); ++i) {
                Path p = path;
                p.push_back(i);
                drops(l, p, Node{St::Maybe, {}}, fs[i], span, out);
            }
            return;
        }
        const hir::LocalId flag = node.st == St::Maybe ? flag_of({l, path}) : hir::LocalId{};
        if (!rewrite_) {
            return;
        }
        hir::Stmt& d = m_->stmt(StmtKind::Drop, span);
        d.place = path_expr(l, path, span);
        d.local = flag;
        out.push_back(&d);
    }
    // The drops of one scope, its locals in reverse order; they are then not there.
    void drop_scope(const Scope& sc, Span span, std::vector<const hir::Stmt*>& out) {
        if (flow_.dead) {
            return;
        }
        for (const hir::LocalId l : std::views::reverse(sc.locals)) { // reverse declaration
            if (const auto n = flow_.owned.find(l); n != flow_.owned.end()) {
                drops(l, {}, n->second, (*m_)[l].type, span, out);
            }
        }
    }
    [[nodiscard]] bool owes(const Scope& sc) const {
        if (flow_.dead) {
            return false;
        }
        return std::any_of(sc.locals.begin(), sc.locals.end(), [&](hir::LocalId l) {
            const auto n = flow_.owned.find(l);
            return n != flow_.owned.end() &&
                   (!n->second.kids.empty() || n->second.st != St::Uninit);
        });
    }
    void forget(const Scope& sc) {
        for (const hir::LocalId l : sc.locals) {
            flow_.owned.erase(l);
        }
    }
    void declare(hir::LocalId l) {
        if (!needs((*m_)[l].type)) {
            return;
        }
        scopes_.back().locals.push_back(l);
        set(l, {}, St::Init);
    }

    // ---- Functions

    const hir::Expr* function_body(const hir::Function& f) {
        scopes_.push_back({}); // the parameters'
        std::vector<const hir::Stmt*> pre;
        for (const hir::LocalId p : f.params) {
            declare(p);
            for (const auto& [k, flag] : flags_under(p, {})) {
                pre.push_back(let_flag(flag, true, f.span));
            }
        }
        const hir::Expr* body = expr(*f.body, true);
        return close(scopes_.size() - 1, std::move(pre), body, f.body->span);
    }

    // The end of the scopes from `depth` up: `value` computed into a local first if anything is
    // dropped, then the drops, then the value.
    const hir::Expr* close(std::size_t depth, std::vector<const hir::Stmt*> pre,
                           const hir::Expr* value, Span span) {
        const bool owing = std::any_of(scopes_.begin() + static_cast<std::ptrdiff_t>(depth),
                                       scopes_.end(), [&](const Scope& s) { return owes(s); });
        std::vector<const hir::Stmt*> out;
        for (std::size_t i = depth; i < scopes_.size(); ++i) { // a tail's temporaries' flags,
            if (scopes_[i].temps) { // declared before it runs, as a statement's are (BUG-0075)
                for (const hir::LocalId t : scopes_[i].locals) {
                    for (const auto& [k, flag] : flags_under(t, {})) {
                        out.push_back(let_flag(flag, false, span));
                    }
                }
            }
        }
        out.insert(out.end(), pre.begin(), pre.end());
        const hir::Expr* result = value;
        if (owing && value != nullptr) {
            if (unit(value->type)) {
                hir::Stmt& s = m_->stmt(StmtKind::Expr, value->span);
                s.value = value;
                out.push_back(&s);
                result = nullptr;
            } else {
                const hir::LocalId r = hidden(value->type, value->span);
                hir::Stmt& s = m_->stmt(StmtKind::Let, value->span);
                s.local = r;
                s.value = value;
                out.push_back(&s);
                result = local_expr(r, value->span);
            }
        }
        for (std::size_t i = scopes_.size(); i > depth; --i) {
            drop_scope(scopes_[i - 1], span, out);
            forget(scopes_[i - 1]);
        }
        scopes_.resize(depth);
        if (out.empty() && result == value) {
            return value;
        }
        const TypeId t = value != nullptr ? value->type : m_->types.unit();
        if (result == nullptr && value != nullptr && unit(value->type) &&
            ty(value->type).kind == TypeKind::Unit) {
            return block(std::move(out), nullptr, t, span);
        }
        return block(std::move(out), result, t, span);
    }

    // ---- Statements

    void stmts(const std::vector<const hir::Stmt*>& in, std::vector<const hir::Stmt*>& out) {
        for (const hir::Stmt* s : in) {
            stmt(*s, out);
        }
    }

    // One statement, with a scope for its temporaries, dropped after it.
    void stmt(const hir::Stmt& s, std::vector<const hir::Stmt*>& out) {
        scopes_.push_back({{}, true});
        const std::size_t depth = scopes_.size() - 1;
        std::vector<const hir::Stmt*> main;
        statement(s, main);
        for (const hir::LocalId t : scopes_[depth].locals) { // flags of temps, before they are
            for (const auto& [k, flag] : flags_under(t, {})) {
                out.push_back(let_flag(flag, false, s.span));
            }
        }
        out.insert(out.end(), main.begin(), main.end());
        drop_scope(scopes_[depth], s.span, out);
        forget(scopes_[depth]);
        scopes_.resize(depth);
    }

    // NOLINTNEXTLINE(readability-function-cognitive-complexity)
    void statement(const hir::Stmt& s, std::vector<const hir::Stmt*>& out) {
        switch (s.kind) {
        case StmtKind::Let: {
            hir::Stmt& n = copy(s);
            n.value = s.value != nullptr ? expr(*s.value, true) : nullptr;
            out.push_back(&n);
            const hir::Local& l = (*m_)[s.local];
            if (!needs(l.type) || s.value == nullptr) {
                return;
            }
            if (!l.name.valid()) { // `let _ = make()`: dropped here
                set(s.local, {}, St::Init);
                drops(s.local, {}, Node{St::Init, {}}, l.type, s.span, out);
                set(s.local, {}, St::Uninit);
                return;
            }
            // declared in the enclosing block's scope, under this statement's
            scopes_[scopes_.size() - 2].locals.push_back(s.local);
            set(s.local, {}, St::Init);
            for (const auto& [k, flag] : flags_under(s.local, {})) {
                out.push_back(let_flag(flag, true, s.span));
            }
            return;
        }
        case StmtKind::Assign:
            assign(s, out);
            return;
        case StmtKind::Expr: {
            const hir::Expr* v = expr(*s.value, true);
            if (needs(s.value->type) && !flow_.dead) { // a value made and dropped at once
                const hir::LocalId t = hidden(s.value->type, s.span);
                hir::Stmt& n = m_->stmt(StmtKind::Let, s.span);
                n.local = t;
                n.value = v;
                out.push_back(&n);
                drops(t, {}, Node{St::Init, {}}, s.value->type, s.span, out);
                return;
            }
            hir::Stmt& n = copy(s);
            n.value = v;
            out.push_back(&n);
            return;
        }
        case StmtKind::Return: {
            const hir::Expr* v = s.value != nullptr ? expr(*s.value, true) : nullptr;
            std::vector<const hir::Stmt*> drops_out;
            const hir::Expr* r = leave(0, v, s.span, drops_out);
            out.insert(out.end(), drops_out.begin(), drops_out.end());
            hir::Stmt& n = copy(s);
            n.value = r;
            out.push_back(&n);
            flow_.dead = true;
            return;
        }
        case StmtKind::Break:
        case StmtKind::Continue: {
            if (loops_.empty()) {
                out.push_back(&s);
                return;
            }
            Loop& lp = loops_.back();
            std::vector<const hir::Stmt*> drops_out;
            (void)leave(lp.depth, nullptr, s.span, drops_out);
            out.insert(out.end(), drops_out.begin(), drops_out.end());
            Flow& to = s.kind == StmtKind::Break ? lp.breaks : lp.continues;
            to = join(to, after_leaving(lp.depth));
            out.push_back(&s);
            flow_.dead = true;
            return;
        }
        case StmtKind::While:
            loop(s, out);
            return;
        case StmtKind::Assert:
        case StmtKind::Assume:
        case StmtKind::Drop:
        case StmtKind::Opaque:
            out.push_back(&s);
            return;
        }
    }

    // What a way out to `depth` drops, `value` first computed into a local if it must be. The
    // scopes stay: the code after this is unreachable, and the caller marks it so.
    const hir::Expr* leave(std::size_t depth, const hir::Expr* value, Span span,
                           std::vector<const hir::Stmt*>& out) {
        const bool owing = std::any_of(scopes_.begin() + static_cast<std::ptrdiff_t>(depth),
                                       scopes_.end(), [&](const Scope& sc) { return owes(sc); });
        const hir::Expr* result = value;
        if (owing && value != nullptr && !unit(value->type)) {
            const hir::LocalId r = hidden(value->type, value->span);
            hir::Stmt& s = m_->stmt(StmtKind::Let, value->span);
            s.local = r;
            s.value = value;
            out.push_back(&s);
            result = local_expr(r, value->span);
        }
        for (std::size_t i = scopes_.size(); i > depth; --i) {
            drop_scope(scopes_[i - 1], span, out);
        }
        return result;
    }
    // The flow a jump out to `depth` carries: without the scopes it leaves.
    Flow after_leaving(std::size_t depth) {
        Flow f = flow_;
        for (std::size_t i = depth; i < scopes_.size(); ++i) {
            for (const hir::LocalId l : scopes_[i].locals) {
                f.owned.erase(l);
            }
        }
        return f;
    }

    void assign(const hir::Stmt& s, std::vector<const hir::Stmt*>& out) {
        const TypeId t = s.place->type;
        const auto path = path_of(*s.place);
        if (!needs(t)) {
            hir::Stmt& n = copy(s);
            n.value = expr(*s.value, true);
            out.push_back(&n);
            return;
        }
        const hir::Expr* place = s.place;
        const auto key = path ? std::nullopt : place_key(*place); // as written: `a[1]` is `[#1]`
        if (place->kind == ExprKind::Index && place->kids[1]->kind != ExprKind::Local &&
            rewrite_) { // `a[f()] = v`: the index once, first, as the place always is
            const hir::LocalId k = hidden(place->kids[1]->type, place->kids[1]->span);
            hir::Stmt& let = m_->stmt(StmtKind::Let, place->kids[1]->span);
            let.local = k;
            let.value = expr(*place->kids[1], true);
            out.push_back(&let);
            hir::Expr& at = m_->exprs.emplace_back(*place);
            at.kids = {place->kids[0], local_expr(k, place->kids[1]->span)};
            place = &at;
        }
        const hir::Expr* v = expr(*s.value, true);
        St old = St::Init; // through a reference or an index, the place always holds a value
        if (path) {
            old = state(path->first, path->second);
        } else if (key && vacated_.erase(*key) > 0) {
            old = St::Uninit; // moved out just before, to be put back (keel-ownership(7) MOVES)
        }
        if (flow_.dead) {
            hir::Stmt& n = copy(s);
            n.value = v;
            out.push_back(&n);
            return;
        }
        if (old != St::Uninit) { // the old value goes, after the new one is computed
            const hir::LocalId keep = hidden(t, s.span);
            hir::Stmt& k = m_->stmt(StmtKind::Let, s.span);
            k.local = keep;
            k.value = v;
            out.push_back(&k);
            if (path) {
                drops(path->first, path->second, node_at(path->first, path->second), t, s.span,
                      out);
            } else if (rewrite_) {
                hir::Stmt& d = m_->stmt(StmtKind::Drop, s.span);
                d.place = place;
                out.push_back(&d);
            }
            v = local_expr(keep, s.span);
        }
        hir::Stmt& n = copy(s);
        n.place = place;
        n.value = v;
        out.push_back(&n);
        if (path) {
            set(path->first, path->second, St::Init);
            flags_now(path->first, path->second, true, s.span, out);
        }
    }

    // `while c { body }`: the state at its head is the fixpoint of entering and going round.
    void loop(const hir::Stmt& s, std::vector<const hir::Stmt*>& out) {
        Flow head = flow_;
        if (rewrite_) {
            head = heads_.at(&s);
        } else {
            for (int round = 0; round < 64; ++round) { // the lattice is finite and small
                flow_ = head;
                std::vector<const hir::Stmt*> scratch;
                Flow exit;
                const Flow end = iteration(s, scratch, exit);
                const Flow next = join(join(head, end), head);
                if (next == head) {
                    break;
                }
                head = join(head, end);
            }
            heads_[&s] = head;
        }
        flow_ = head;
        Flow exit;
        std::vector<const hir::Stmt*> body;
        (void)iteration(s, body, exit);
        flow_ = exit;
        hir::Stmt& n = copy(s);
        if (rewrite_) {
            n.value = cond_;
            n.body = block(std::move(body), nullptr, m_->types.unit(), s.body->span);
            n.step = step_;
        }
        out.push_back(&n);
    }

    // One round of a loop: its condition, its body, its step. Returns the state at the end of
    // the round (going back to the head); `exit` gets the state leaving the loop.
    Flow iteration(const hir::Stmt& s, std::vector<const hir::Stmt*>& body, Flow& exit) {
        // the condition's temporaries go before the body runs, and before leaving
        scopes_.push_back({{}, true});
        const std::size_t cdepth = scopes_.size() - 1;
        const hir::Expr* c = expr(*s.value, true);
        std::vector<const hir::Stmt*> cond_drops;
        drop_scope(scopes_[cdepth], s.span, cond_drops);
        const bool hoist = !cond_drops.empty() || !scopes_[cdepth].locals.empty();
        forget(scopes_[cdepth]);
        scopes_.resize(cdepth);
        const hir::Expr* cond = c;
        if (hoist && rewrite_) { // while true { let b = c; drops; if !b { break }; ... }
            const hir::LocalId b = hidden(m_->types.boolean(), s.value->span);
            hir::Stmt& let = m_->stmt(StmtKind::Let, s.value->span);
            let.local = b;
            let.value = c;
            body.push_back(&let);
            body.insert(body.end(), cond_drops.begin(), cond_drops.end());
            hir::Expr& no =
                m_->expr(ExprKind::Unary, m_->types.boolean(), hir::Mode::Exec, s.value->span);
            no.unop = ast::UnOp::Not;
            no.kids = {local_expr(b, s.value->span)};
            const hir::Stmt& brk = m_->stmt(StmtKind::Break, s.value->span);
            hir::Expr& iff =
                m_->expr(ExprKind::If, m_->types.unit(), hir::Mode::Exec, s.value->span);
            iff.kids = {&no, block({&brk}, nullptr, m_->types.unit(), s.value->span)};
            hir::Stmt& test = m_->stmt(StmtKind::Expr, s.value->span);
            test.value = &iff;
            body.push_back(&test);
            cond = boolean(true, s.value->span);
        }
        exit = flow_; // the condition false
        loops_.push_back({scopes_.size(), Flow{true, {}}, Flow{true, {}}});
        const hir::Expr* b = s.body != nullptr ? expr(*s.body, true) : nullptr;
        if (b != nullptr) {
            hir::Stmt& run = m_->stmt(StmtKind::Expr, s.body->span);
            run.value = b;
            body.push_back(&run);
        }
        const Loop lp = loops_.back();
        loops_.pop_back();
        flow_ = join(flow_, lp.continues);
        const hir::Stmt* step = nullptr;
        if (s.step != nullptr) {
            std::vector<const hir::Stmt*> st;
            stmt(*s.step, st);
            step = st.size() == 1
                       ? st.front()
                       : expr_stmt(block(std::move(st), nullptr, m_->types.unit(), s.step->span));
        }
        exit = join(exit, lp.breaks);
        cond_ = cond;
        step_ = step;
        return flow_;
    }

    const hir::Stmt* expr_stmt(const hir::Expr* e) {
        hir::Stmt& s = m_->stmt(StmtKind::Expr, e->span);
        s.value = e;
        return &s;
    }

    hir::Stmt& copy(const hir::Stmt& s) { return m_->stmts.emplace_back(s); }

    // ---- Places

    // `l.f.g` as a local and a field path, if the expression is one (not through a reference).
    std::optional<std::pair<hir::LocalId, Path>> path_of(const hir::Expr& e) {
        if (e.kind == ExprKind::Local || e.kind == ExprKind::Temp) {
            return std::make_pair(e.local, Path{});
        }
        if (e.kind == ExprKind::Field && ty(e.kids[0]->type).kind != TypeKind::Ref) {
            auto base = path_of(*e.kids[0]);
            if (base) {
                base->second.push_back(static_cast<std::uint32_t>(e.value));
            }
            return base;
        }
        return std::nullopt;
    }
    [[nodiscard]] static bool is_place(const hir::Expr& e) {
        return e.kind == ExprKind::Local || e.kind == ExprKind::Field || e.kind == ExprKind::Temp ||
               e.kind == ExprKind::Index ||
               (e.kind == ExprKind::Unary && e.unop == ast::UnOp::Deref);
    }
    Node node_at(hir::LocalId l, const Path& path) {
        const auto it = flow_.owned.find(l);
        if (it == flow_.owned.end()) {
            return Node{St::Uninit, {}};
        }
        const Node* n = &it->second;
        for (const std::uint32_t i : path) {
            if (n->kids.empty()) {
                return Node{n->st, {}};
            }
            const auto k = n->kids.find(i);
            if (k == n->kids.end()) {
                return Node{St::Uninit, {}};
            }
            n = &k->second;
        }
        return *n;
    }
    static St whole(const Node& n) {
        if (n.kids.empty()) {
            return n.st;
        }
        std::optional<St> s;
        for (const auto& [i, k] : n.kids) {
            const St w = whole(k);
            s = s ? either(*s, w) : w;
        }
        return s.value_or(St::Init);
    }
    St state(hir::LocalId l, const Path& path) { return whole(node_at(l, path)); }

    // `*r`, `a[k]` or `r.f` read as a value that needs dropping: moved out, to be put back by this
    // statement or the next (keel-ownership(7) MOVES), so that write drops nothing.
    void vacate(const hir::Expr& e, bool consume) {
        if (consume && needs(e.type)) {
            if (const auto k = place_key(e)) {
                vacated_.insert(*k);
            }
        }
    }
    // A place written the same way twice has the same key: `*(l3)`, `l2.1[l5]`.
    [[nodiscard]] std::optional<std::string> place_key(const hir::Expr& e) const {
        if (e.kind == ExprKind::Local) {
            return "l" + std::to_string(e.local.raw());
        }
        if (e.kind == ExprKind::Field) {
            const auto base = place_key(*e.kids[0]);
            return base ? std::optional(*base + "." + std::to_string(e.value)) : std::nullopt;
        }
        if (e.kind == ExprKind::Unary && e.unop == ast::UnOp::Deref) {
            const auto base = place_key(*e.kids[0]);
            return base ? std::optional("*(" + *base + ")") : std::nullopt;
        }
        if (e.kind == ExprKind::Index && e.kids[1]->kind == ExprKind::Local) {
            const auto base = place_key(*e.kids[0]);
            const auto at = place_key(*e.kids[1]);
            return base && at ? std::optional(*base + "[" + *at + "]") : std::nullopt;
        }
        if (e.kind == ExprKind::Index && e.kids[1]->kind == ExprKind::Int) { // `a[1]`, by value
            const auto base = place_key(*e.kids[0]);
            return base ? std::optional(*base + "[#" + std::to_string(e.kids[1]->value) + "]")
                        : std::nullopt;
        }
        return std::nullopt;
    }

    // A move of `e` (read as a value): it is not there afterwards. Returns the read, after the
    // flags that say so when it has any.
    const hir::Expr* moved(const hir::Expr& e, const hir::Expr* read) {
        if (!needs(e.type)) {
            return read;
        }
        const auto path = path_of(e);
        if (!path || !tracked(path->first)) {
            return read;
        }
        set(path->first, path->second, St::Uninit);
        std::vector<const hir::Stmt*> fl;
        flags_now(path->first, path->second, false, e.span, fl);
        if (fl.empty()) {
            return read;
        }
        return block(std::move(fl), read, e.type, e.span); // `{ f = false; x }`
    }
    [[nodiscard]] bool tracked(hir::LocalId l) const {
        return std::any_of(scopes_.begin(), scopes_.end(), [&](const Scope& s) {
            return std::find(s.locals.begin(), s.locals.end(), l) != s.locals.end();
        });
    }

    // ---- Expressions

    // `consume`: read as a value (a place read so moves); else read as a place (borrowed, a
    // field taken, matched), where a value that needs dropping becomes a temporary.
    // NOLINTNEXTLINE(readability-function-cognitive-complexity)
    const hir::Expr* expr(const hir::Expr& e, bool consume) {
        if (!consume && !is_place(e) && needs(e.type)) {
            return temp(e);
        }
        switch (e.kind) {
        case ExprKind::Local:
            return consume ? moved(e, &e) : &e;
        case ExprKind::Field: {
            if (!path_of(e)) { // `p.a` with `p: &mut T`, or `a[k].f`: moved out, to be put back
                vacate(e, consume); // like `*r` (BUG-0068)
            }
            hir::Expr& n = m_->exprs.emplace_back(e);
            n.kids = {expr(*e.kids[0], false)};
            return consume ? moved(e, &n) : &n;
        }
        case ExprKind::Unary:
            if (e.unop == ast::UnOp::Deref) { // pointed through: the pointee may move out
                vacate(e, consume);
                return rebuilt(e, {false});
            }
            if (e.unop == ast::UnOp::Ref || e.unop == ast::UnOp::RefMut) { // borrowed: not moved
                return rebuilt(e, {false});
            }
            return rebuilt(e, {true});
        case ExprKind::Index:
            vacate(e, consume);
            return rebuilt(e, {false, true});
        case ExprKind::Len:
            return rebuilt(e, {false});
        case ExprKind::Asm: { // ins read; outs written in place: all scalars (keel-trusted(7))
            std::vector<bool> reads;
            for (const hir::AsmOperand& op : e.asm_ops) {
                if (op.dir != ast::AsmDir::Clobber) {
                    reads.push_back(op.dir == ast::AsmDir::In);
                }
            }
            return rebuilt(e, reads);
        }
        case ExprKind::Block:
            return block_expr(e);
        case ExprKind::If:
            return if_expr(e);
        case ExprKind::Match:
            return match(e);
        case ExprKind::Call: {
            const hir::Expr* r = rebuilt(e, {});
            if (ty(e.type).kind == TypeKind::Never) {
                flow_.dead = true;
            }
            return r;
        }
        case ExprKind::Int:
        case ExprKind::Bool:
        case ExprKind::Str:
        case ExprKind::Item:
        case ExprKind::Builtin:
        case ExprKind::Binary:
        case ExprKind::Cast:
        case ExprKind::Array:
        case ExprKind::Repeat:
        case ExprKind::StructLit:
        case ExprKind::Variant:
        case ExprKind::Result:
        case ExprKind::Old:
        case ExprKind::Quant:
        case ExprKind::SpecOp:
        case ExprKind::Opaque:
        case ExprKind::Temp:
            return rebuilt(e, {});
        }
        return &e;
    }

    // e with its kids rewritten in order, each read as a value unless `places` says otherwise.
    const hir::Expr* rebuilt(const hir::Expr& e, const std::vector<bool>& places) {
        if (e.kids.empty()) {
            return &e;
        }
        hir::Expr& n = m_->exprs.emplace_back(e);
        for (std::size_t i = 0; i < e.kids.size(); ++i) {
            const bool consume = i < places.size() ? places[i] : true;
            n.kids[i] = expr(*e.kids[i], consume);
        }
        return &n;
    }

    // A value that needs dropping read as a place: stored in a temporary of the statement.
    const hir::Expr* temp(const hir::Expr& e) {
        const hir::Expr* inner = expr(e, true);
        auto [it, fresh] = temps_.try_emplace(&e);
        if (fresh) {
            it->second = hidden(e.type, e.span);
        }
        const hir::LocalId t = it->second;
        for (Scope& sc : std::views::reverse(scopes_)) { // the innermost statement's
            if (sc.temps) {
                sc.locals.push_back(t);
                break;
            }
        }
        set(t, {}, St::Init);
        std::vector<const hir::Stmt*> fl;
        flags_now(t, {}, true, e.span, fl);
        if (!fl.empty()) { // `{ let v = make(); f = true; v }`: the flag says it is there
            const hir::LocalId v = hidden(e.type, e.span);
            hir::Stmt& let = m_->stmt(StmtKind::Let, e.span);
            let.local = v;
            let.value = inner;
            fl.insert(fl.begin(), &let);
            inner = block(std::move(fl), local_expr(v, e.span), e.type, e.span);
        }
        hir::Expr& n = m_->expr(ExprKind::Temp, e.type, hir::Mode::Exec, e.span);
        n.kids = {inner};
        n.local = t;
        return &n;
    }

    const hir::Expr* block_expr(const hir::Expr& e) {
        scopes_.push_back({});
        const std::size_t depth = scopes_.size() - 1;
        std::vector<const hir::Stmt*> out;
        stmts(e.stmts, out);
        const hir::Expr* value = nullptr;
        if (!e.kids.empty()) { // its temporaries are the block's, dropped first
            scopes_.push_back({{}, true});
            value = expr(*e.kids[0], true);
        }
        const hir::Expr* closed = close(depth, {}, value, e.span);
        if (!rewrite_) {
            return &e;
        }
        hir::Expr& n = m_->exprs.emplace_back(e);
        n.stmts = std::move(out);
        n.kids.clear();
        if (closed != nullptr) {
            if (closed->kind == ExprKind::Block && closed != value) {
                n.stmts.insert(n.stmts.end(), closed->stmts.begin(), closed->stmts.end());
                n.kids = closed->kids;
            } else {
                n.kids = {closed};
            }
        }
        return &n;
    }

    const hir::Expr* if_expr(const hir::Expr& e) {
        scopes_.push_back({{}, true}); // the condition's temporaries: dropped before a branch
        const std::size_t depth = scopes_.size() - 1;
        const hir::Expr* c = expr(*e.kids[0], true);
        std::vector<const hir::Stmt*> pre;
        const bool temps = !scopes_[depth].locals.empty();
        if (temps && rewrite_) {
            const hir::LocalId b = hidden(m_->types.boolean(), e.kids[0]->span);
            hir::Stmt& let = m_->stmt(StmtKind::Let, e.kids[0]->span);
            let.local = b;
            let.value = c;
            pre.push_back(&let);
            c = local_expr(b, e.kids[0]->span);
        }
        drop_scope(scopes_[depth], e.kids[0]->span, pre);
        forget(scopes_[depth]);
        scopes_.resize(depth);
        const Flow before = flow_;
        const hir::Expr* then = expr(*e.kids[1], true);
        const Flow after = flow_;
        const hir::Expr* other = nullptr;
        flow_ = before;
        if (e.kids.size() > 2) {
            other = expr(*e.kids[2], true);
        }
        flow_ = join(after, flow_);
        hir::Expr& n = m_->exprs.emplace_back(e);
        n.kids = {c, then};
        if (other != nullptr) {
            n.kids.push_back(other);
        }
        if (pre.empty()) {
            return &n;
        }
        return block(std::move(pre), &n, e.type, e.span);
    }

    // ---- match

    // Does the pattern bind by value a part that needs dropping (so the arm takes the subject)?
    bool takes(const hir::Pattern& p) {
        if (p.kind == hir::PatternKind::Binding) {
            return needs((*m_)[p.local].type);
        }
        return std::any_of(p.kids.begin(), p.kids.end(),
                           [&](const hir::Pattern* k) { return takes(*k); });
    }
    // The pattern with each `_` over a part that needs dropping bound to a hidden local of the arm.
    const hir::Pattern* hide(const hir::Pattern& p, std::vector<hir::LocalId>& bound) {
        if (p.kind == hir::PatternKind::Binding) {
            bound.push_back(p.local);
            return &p;
        }
        if (p.kind == hir::PatternKind::Wildcard) {
            if (!needs(p.type)) {
                return &p;
            }
            auto [it, fresh] = hidden_.try_emplace(&p);
            if (fresh) {
                it->second = hidden(p.type, p.span);
            }
            bound.push_back(it->second);
            hir::Pattern& b = m_->pattern(hir::PatternKind::Binding, p.type, p.span);
            b.local = it->second;
            return &b;
        }
        if (p.kids.empty()) {
            return &p;
        }
        if (own_drop(p.type) && needs(p.type)) { // taken apart: O0007 was reported before
            return &p;
        }
        hir::Pattern& n = m_->patterns.emplace_back(p);
        for (std::size_t i = 0; i < p.kids.size(); ++i) {
            n.kids[i] = hide(*p.kids[i], bound);
        }
        return &n;
    }
    void bindings(const hir::Pattern& p, std::vector<hir::LocalId>& bound) {
        if (p.kind == hir::PatternKind::Binding) {
            bound.push_back(p.local);
        }
        for (const hir::Pattern* k : p.kids) {
            bindings(*k, bound);
        }
    }

    // NOLINTNEXTLINE(readability-function-cognitive-complexity)
    const hir::Expr* match(const hir::Expr& e) {
        const hir::Expr& subj = *e.kids[0];
        const bool by_ref = ty(subj.type).kind == TypeKind::Ref;
        const hir::Expr* s = expr(subj, by_ref); // a reference is a value; else the place
        const auto path = by_ref ? std::nullopt : path_of(*s);
        const Flow before = flow_;
        Flow after{true, {}};
        hir::Expr& n = m_->exprs.emplace_back(e);
        n.kids = {s};
        for (std::size_t a = 0; a < e.arms.size(); ++a) {
            const hir::Arm& arm = e.arms[a];
            flow_ = before;
            const bool take = !by_ref && takes(*arm.pattern);
            std::vector<hir::LocalId> bound;
            const hir::Pattern* pat = take ? hide(*arm.pattern, bound) : arm.pattern;
            if (!take) {
                bindings(*arm.pattern, bound);
            }
            scopes_.push_back({}); // the arm's bindings
            const std::size_t depth = scopes_.size() - 1;
            if (take && path && tracked(path->first)) {
                set(path->first, path->second, St::Uninit);
            }
            std::vector<const hir::Stmt*> pre;
            if (take && path && tracked(path->first)) {
                flags_now(path->first, path->second, false, arm.span, pre);
            }
            for (const hir::LocalId l : bound) {
                declare(l);
                for (const auto& [k, flag] : flags_under(l, {})) {
                    pre.push_back(let_flag(flag, true, arm.span));
                }
            }
            const hir::Expr* guard = arm.guard != nullptr ? guard_expr(*arm.guard) : nullptr;
            const hir::Expr* body = expr(*arm.body, true);
            const hir::Expr* closed = close(depth, std::move(pre), body, arm.body->span);
            n.arms[a].pattern = pat;
            n.arms[a].guard = guard;
            n.arms[a].body = closed;
            after = join(after, flow_);
        }
        flow_ = after;
        return &n;
    }

    // A guard, whose temporaries are dropped once it is known.
    const hir::Expr* guard_expr(const hir::Expr& g) {
        scopes_.push_back({{}, true});
        const std::size_t depth = scopes_.size() - 1;
        const hir::Expr* v = expr(g, true);
        return close(depth, {}, v, g.span);
    }

    hir::Module* m_;
    hir::Function* fn_ = nullptr;
    bool rewrite_ = false;
    Flow flow_;
    std::vector<Scope> scopes_;
    std::vector<Loop> loops_;
    std::set<Key> flagged_;                              // the first pass's finding
    std::map<Key, hir::LocalId> flags_;                  // the second pass's flags
    std::map<const hir::Stmt*, Flow> heads_;             // each loop's state at its head
    std::map<const hir::Expr*, hir::LocalId> temps_;     // one temporary per expression
    std::map<const hir::Pattern*, hir::LocalId> hidden_; // one hidden binding per `_`
    std::map<TypeId, bool> needs_;
    std::set<std::string> vacated_;   // `*r`, `a[k]`, `r.f` moved out, to be put back at once
    const hir::Expr* cond_ = nullptr; // the last iteration's rewritten loop parts
    const hir::Stmt* step_ = nullptr;
};

} // namespace
// NOLINTEND(misc-no-recursion)

void elaborate_drops(hir::Module& module) {
    Elaborator e(module);
    for (hir::Function& f : module.functions) {
        e.function(f);
    }
}

} // namespace keel::own
