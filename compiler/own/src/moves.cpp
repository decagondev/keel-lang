// Moves (KEEL-071; keel-ownership(7) MOVES, docs/architecture/06-ownership.md section 8): which
// types are Copy, and a forward dataflow over KIR of what may have moved, reporting O0001 at a
// use of a moved value (or part of one) and O0007 at a move out of a reference or an element.
#include "keel/own.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace keel::own {

namespace {

// NOLINTNEXTLINE(misc-no-recursion): as deep as the type
bool copy(const hir::Module& m, hir::TypeId t, std::set<DefId>& seen) {
    const hir::Type& x = m.types[t];
    switch (x.kind) {
    case hir::TypeKind::Unit:
    case hir::TypeKind::Never:
    case hir::TypeKind::Bool:
    case hir::TypeKind::Str:
    case hir::TypeKind::Int:
    case hir::TypeKind::MathInt:
    case hir::TypeKind::Fn:
    case hir::TypeKind::Range:
    case hir::TypeKind::Seq: // spec-only: never moved in compiled code
    case hir::TypeKind::Set:
    case hir::TypeKind::Map:
    case hir::TypeKind::Const:
    case hir::TypeKind::Error: // already reported: no cascade
    case hir::TypeKind::Opaque:
        return true;
    case hir::TypeKind::Param:
        return false; // a generic's T, until bounds say otherwise (KEEL-027)
    case hir::TypeKind::Ref:
        return !x.is_mut; // &T is shared; &mut T is unique
    case hir::TypeKind::Ptr:
        return true; // a raw pointer is an address, and borrows nothing (keel-trusted(7))
    case hir::TypeKind::Array:
    case hir::TypeKind::Slice:
    case hir::TypeKind::Refined: // its base
        return copy(m, x.params[0], seen);
    case hir::TypeKind::Adt: {
        const auto a = m.adts.find(x.def);
        if (a != m.adts.end() &&
            (a->second.drop.valid() || a->second.builtin != hir::Builtin::None)) {
            return false; // a copy would be dropped twice (keel-ownership(7) DROP, KEEL-073)
        }
        if (a == m.adts.end() || !seen.insert(x.def).second) {
            return true; // unknown, or already being looked at (a cycle is through a Box: W4)
        }
        // NOLINTNEXTLINE(misc-no-recursion): through copy()
        const auto part = [&](hir::TypeId p) {
            const hir::Type& pt = m.types[p];
            const hir::TypeId concrete =
                pt.kind == hir::TypeKind::Param && pt.len < x.params.size() ? x.params[pt.len] : p;
            return copy(m, concrete, seen);
        };
        bool all = true;
        for (const hir::AdtField& f : a->second.fields) {
            all = all && part(f.type);
        }
        for (const hir::AdtVariant& v : a->second.variants) {
            for (const hir::TypeId p : v.payload) {
                all = all && part(p);
            }
        }
        seen.erase(x.def);
        return all;
    }
    }
    return true;
}

// A move path: the place's local, then each field or payload step, cut at the first Deref or
// Index (what lies past one is never moved: O0007). Steps are encoded as numbers.
using Path = std::vector<std::uint64_t>;

std::uint64_t step(const Proj& p) {
    const std::uint64_t kind = p.kind == ProjKind::Field ? 1 : 2;
    return (kind << 62U) | (std::uint64_t{p.variant} << 32U) | p.index;
}

struct Cut {
    Path path;
    bool through = false; // the place goes through a Deref or an Index
};

Cut cut(const Place& p) {
    Cut c;
    c.path.push_back(p.local);
    for (const Proj& pr : p.projs) {
        if (pr.kind == ProjKind::Deref || pr.kind == ProjKind::Index) {
            c.through = true;
            break;
        }
        c.path.push_back(step(pr));
    }
    return c;
}

bool prefix(const Path& a, const Path& b) { // a is a prefix of b (or equal)
    return a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin());
}

using State = std::map<Path, Span>; // what may have moved, and where it first did

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): one body
class Moves {
  public:
    Moves(const Body& b, const hir::Module& m, const Interner& names, DiagSink& sink)
        : b_(&b), m_(&m), names_(&names), sink_(&sink) {}

    void run() {
        // to a fixpoint, quietly; then once more, reporting
        std::vector<std::optional<State>> in(b_->blocks.size());
        in[0] = State{};
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t i = 0; i < b_->blocks.size(); ++i) {
                if (!in[i]) {
                    continue;
                }
                State s = *in[i];
                block(b_->blocks[i], s, false);
                for (const BlockId to : successors(b_->blocks[i].term)) {
                    changed = join(in[to], s) || changed;
                }
            }
        }
        for (std::size_t i = 0; i < b_->blocks.size(); ++i) {
            if (in[i]) {
                State s = *in[i];
                block(b_->blocks[i], s, true);
            }
        }
    }

  private:
    static std::vector<BlockId> successors(const Terminator& t) {
        if (t.kind == TermKind::Goto) {
            return {t.target};
        }
        if (t.kind == TermKind::Branch) {
            return {t.target, t.other};
        }
        return {};
    }

    // Union: what may have moved on either way in. True when `to` grew.
    static bool join(std::optional<State>& to, const State& from) {
        if (!to) {
            to = from;
            return true;
        }
        bool grew = false;
        for (const auto& [p, at] : from) {
            grew = to->emplace(p, at).second || grew;
        }
        return grew;
    }

    void block(const Block& bb, State& s, bool report) {
        report_ = report;
        block_ = &bb;
        vacated_.clear();
        for (index_ = 0; index_ < bb.stmts.size(); ++index_) {
            stmt(bb.stmts[index_], s);
        }
        block_ = nullptr;
        if (bb.term.kind == TermKind::Branch) {
            operand_use(bb.term.cond, s, bb.term.span);
        }
    }

    void stmt(const Stmt& st, State& s) {
        switch (st.kind) {
        case StmtKind::Assign:
            rvalue(st.rvalue, s, st.span);
            assign(st.dest, s, st.span);
            return;
        case StmtKind::Call:
            operand_use(st.callee, s, st.span);
            for (const Operand& a : st.args) {
                operand_use(a, s, st.span);
                // a `&mut` passed directly is lent again, not moved (keel-ownership(7) MOVES)
                const bool reborrow =
                    a.kind == OperandKind::Place &&
                    m_->types[m_->types.base(type_of(a.place))].kind == hir::TypeKind::Ref;
                if (!reborrow) {
                    move(a, s, st.span);
                }
            }
            if (st.has_dest) {
                assign(st.dest, s, st.span);
            }
            return;
        case StmtKind::Drop: { // elaborated code only (KEEL-073): what is dropped must be there
            Operand o;
            o.kind = OperandKind::Place;
            o.place = st.dest;
            o.span = st.span;
            operand_use(o, s, st.span);
            return;
        }
        case StmtKind::StorageLive:
        case StmtKind::StorageDead: // a new scope, or the end of one: nothing of it moved
            std::erase_if(s, [&](const auto& kv) { return kv.first.front() == st.local; });
            return;
        }
    }

    void rvalue(const Rvalue& r, State& s, Span span) {
        for (const Operand& o : r.ops) {
            operand_use(o, s, span);
        }
        if (r.kind == RvalueKind::Ref || r.kind == RvalueKind::Slice || r.kind == RvalueKind::Len ||
            r.kind == RvalueKind::Matches) {
            use(r.place, s, span); // borrowed or looked at: used, not moved
        }
        if (r.kind == RvalueKind::Use || r.kind == RvalueKind::Aggregate ||
            r.kind == RvalueKind::Repeat) {
            for (const Operand& o : r.ops) {
                move(o, s, span);
            }
        }
    }

    // Writing a whole new value to a place makes it and its parts usable again. Writing to a
    // part of a moved value is a use of that value; writing through a reference reads it.
    void assign(const Place& dest, State& s, Span span) {
        std::erase_if(vacated_, [&](const Vacated& v) { // put back
            return same(v.place, v.at, dest, index_);
        });
        index_uses(dest, s, span);
        const Cut c = cut(dest);
        if (c.through) {
            use_path(c.path, dest, s, span); // the reference itself must still be there
            return;
        }
        for (const auto& [p, at] : s) {
            if (p.size() < c.path.size() && prefix(p, c.path)) {
                o0001(p, at, span, "assigned to here, as part of a moved value");
                break;
            }
        }
        std::erase_if(s, [&](const auto& kv) { return prefix(c.path, kv.first); });
    }

    void operand_use(const Operand& o, State& s, Span span) {
        if (o.kind == OperandKind::Place) {
            use(o.place, s, o.span.file.valid() ? o.span : span);
        }
    }

    void index_uses(const Place& p, State& s, Span span) {
        for (const Proj& pr : p.projs) {
            if (pr.kind == ProjKind::Index) {
                use_path(Path{pr.index_local}, Place{pr.index_local, {}}, s, span);
            }
        }
    }

    // A read of p: nothing it overlaps may have moved.
    void use(const Place& p, State& s, Span span) {
        for (const Vacated& v : vacated_) {
            if (may_overlap(v.place, v.at, p, index_)) {
                vacant_use(v.place, span);
                return;
            }
        }
        index_uses(p, s, span);
        use_path(cut(p).path, p, s, span);
    }

    void use_path(const Path& path, const Place& p, State& s, Span span) {
        (void)p;
        for (const auto& [moved, at] : s) {
            if (prefix(moved, path) || prefix(path, moved)) {
                o0001(moved, at, span, "used here after the move");
                return;
            }
        }
    }

    // Moving o, if its type is not Copy: recorded, or O0007 when it goes through a reference or
    // an element.
    void move(const Operand& o, State& s, Span span) {
        if (o.kind != OperandKind::Place || is_copy(*m_, type_of(o.place))) {
            return;
        }
        const Span at = o.span.file.valid() ? o.span : span;
        const Cut c = cut(o.place);
        if (c.through && refilled(o.place)) { // keel-ownership(7) MOVES: put back at once
            vacated_.push_back({o.place, index_});
            return;
        }
        if (c.through) {
            if (report_ && reported_.insert({at.lo, 7}).second) {
                Diagnostic d(Code::O0007, at,
                             "cannot move `" + shown(o.place) + "` out of " +
                                 (through_index(o.place) ? "an array element" : "a reference"));
                d.with_label(at, "moved here, which would leave the place without a value");
                d.with_help(
                    "borrow it with `&` or `&mut`, move its whole owner, put a value back in the "
                    "next statement, or take it with `mem.replace` (std.mem(3))");
                note_instance(d, *b_, *names_);
                sink_->report(std::move(d));
            }
            return;
        }
        if (const auto whole = own_drop_part(o.place)) { // keel-ownership(7) DROP
            if (report_ && reported_.insert({at.lo, 7}).second) {
                Diagnostic d(Code::O0007, at,
                             "cannot move `" + shown(o.place) + "` out: `" +
                                 m_->types.name(*whole) + "` has its own `Drop`");
                d.with_label(at, "moved here; its `drop` needs all of it");
                d.with_help("borrow it with `&` or `&mut`, or move the whole value");
                note_instance(d, *b_, *names_);
                sink_->report(std::move(d));
            }
            return;
        }
        s.emplace(c.path, at);
    }

    // keel-ownership(7) MOVES (KEEL-091): a value may move out of `*r` or `a[i]` when this
    // statement or the next writes that place again. Nothing runs between, and nothing unwinds,
    // so nothing can see it empty; reading it before then is O0001 (`vacated_`).
    [[nodiscard]] bool refilled(const Place& p) const {
        if (block_ == nullptr) {
            return false;
        }
        const std::vector<Stmt>& stmts = block_->stmts;
        const auto writes = [&](std::size_t j) {
            const Stmt& st = stmts[j];
            return (st.kind == StmtKind::Assign || (st.kind == StmtKind::Call && st.has_dest)) &&
                   same(st.dest, j, p, index_);
        };
        if (index_ < stmts.size() && writes(index_)) {
            return true;
        }
        for (std::size_t j = index_ + 1; j < stmts.size(); ++j) {
            const Stmt& st = stmts[j];
            if (st.kind == StmtKind::StorageLive || st.kind == StmtKind::StorageDead ||
                (constant_at(j).has_value() && st.dest.local != p.local)) {
                continue; // `_5 = 1`, an index for the write, reads nothing
            }
            return writes(j);
        }
        return false;
    }
    // The constant statement j of this block puts in a whole local, if that is what it does.
    [[nodiscard]] std::optional<std::pair<std::uint64_t, bool>> constant_at(std::size_t j) const {
        const Stmt& st = block_->stmts[j];
        if (st.kind != StmtKind::Assign || !st.dest.projs.empty() ||
            st.rvalue.kind != RvalueKind::Use || st.rvalue.ops.empty() ||
            st.rvalue.ops[0].kind != OperandKind::Const || st.rvalue.ops[0].constant == nullptr ||
            st.rvalue.ops[0].constant->kind != hir::ExprKind::Int) {
            return std::nullopt;
        }
        return std::pair{st.rvalue.ops[0].constant->value, st.rvalue.ops[0].constant->negative};
    }
    // The constant local x holds at statement `at` of this block: what the last statement before
    // it to write x put there, if that was a constant.
    [[nodiscard]] std::optional<std::pair<std::uint64_t, bool>> known(LocalId x,
                                                                      std::size_t at) const {
        for (std::size_t j = std::min(at, block_->stmts.size()); j-- > 0;) {
            const Stmt& st = block_->stmts[j];
            const bool assigns = st.kind == StmtKind::Assign || st.kind == StmtKind::Call;
            if (assigns && st.has_dest && st.dest.local == x) {
                return st.dest.projs.empty() ? constant_at(j) : std::nullopt;
            }
        }
        return std::nullopt;
    }
    // Places a (at statement ia) and b (at ib) of this block are one place: the same local and
    // projections, an index the same local or the same constant (`a[1]` and `a[1]`, each `1` its
    // own temporary).
    [[nodiscard]] bool same(const Place& a, std::size_t ia, const Place& b, std::size_t ib) const {
        if (a.local != b.local || a.projs.size() != b.projs.size()) {
            return false;
        }
        for (std::size_t k = 0; k < a.projs.size(); ++k) {
            const Proj& x = a.projs[k];
            const Proj& y = b.projs[k];
            if (x.kind != y.kind || x.index != y.index || x.variant != y.variant) {
                return false;
            }
            if (x.kind == ProjKind::Index && x.index_local != y.index_local) {
                const auto u = known(x.index_local, ia);
                if (!u || u != known(y.index_local, ib)) {
                    return false;
                }
            }
        }
        return true;
    }
    // Places a (at statement ia) and b (at ib) may share a part: one may be inside the other.
    // Two indexes are one element unless both are known constants that differ.
    [[nodiscard]] bool may_overlap(const Place& a, std::size_t ia, const Place& b,
                                   std::size_t ib) const {
        if (a.local != b.local) {
            return false;
        }
        const std::size_t n = std::min(a.projs.size(), b.projs.size());
        for (std::size_t k = 0; k < n; ++k) {
            const Proj& x = a.projs[k];
            const Proj& y = b.projs[k];
            if (x.kind != y.kind) {
                return true; // a different view of the same storage: assume it overlaps
            }
            if (x.kind == ProjKind::Index) {
                if (x.index_local == y.index_local) {
                    continue;
                }
                const auto u = known(x.index_local, ia);
                const auto w = known(y.index_local, ib);
                if (u && w && u != w) {
                    return false;
                }
                continue;
            }
            if (x.index != y.index || x.variant != y.variant) {
                return false;
            }
        }
        return true;
    }
    [[nodiscard]] static bool same_proj(const Proj& a, const Proj& b) {
        return a.kind == b.kind && a.index == b.index && a.variant == b.variant &&
               a.index_local == b.index_local;
    }
    [[nodiscard]] static bool same(const Place& a, const Place& b) {
        return a.local == b.local && a.projs.size() == b.projs.size() &&
               std::equal(a.projs.begin(), a.projs.end(), b.projs.begin(), same_proj);
    }
    void vacant_use(const Place& v, Span here) {
        if (!report_ || !reported_.insert({here.lo, 1}).second) {
            return;
        }
        Diagnostic d(Code::O0001, here, "use of moved value `" + shown(v) + "`");
        d.with_label(here, "used here, before a value is put back");
        d.with_help("put a value back first: a place behind a reference may be empty for no "
                    "longer than one statement (keel-ownership(7) MOVES)");
        note_instance(d, *b_, *names_);
        sink_->report(std::move(d));
    }

    // The type with its own `drop` that a move of `p` would take a part out of, if any.
    [[nodiscard]] std::optional<hir::TypeId> own_drop_part(const Place& p) const {
        hir::TypeId t = b_->locals[p.local].type;
        for (const Proj& pr : p.projs) {
            if (pr.kind == ProjKind::Field || pr.kind == ProjKind::VariantField) {
                const hir::Type& x = m_->types[m_->types.base(t)];
                if (x.kind == hir::TypeKind::Adt && m_->adts.contains(x.def) &&
                    m_->adts.at(x.def).drop.valid()) {
                    return t;
                }
            }
            t = pr.type;
        }
        return std::nullopt;
    }

    void o0001(const Path& moved, Span moved_at, Span here, const std::string& what) {
        if (!report_ || !reported_.insert({here.lo, 1}).second) {
            return;
        }
        const std::string name = shown(moved);
        Diagnostic d(Code::O0001, here, "use of moved value `" + name + "`");
        if (moved_at.file == here.file && moved_at.lo == here.lo) {
            d.with_label(here, "moved here by the loop's previous iteration");
        } else {
            d.with_label(here, what);
            d.with_label(moved_at, "`" + name + "` moved here");
        }
        d.with_help("borrow it with `&` instead of moving it, or give the variable a new value "
                    "before this use");
        note_instance(d, *b_, *names_);
        sink_->report(std::move(d));
    }

    [[nodiscard]] hir::TypeId type_of(const Place& p) const {
        return p.projs.empty() ? b_->locals[p.local].type : p.projs.back().type;
    }

    [[nodiscard]] static bool through_index(const Place& p) {
        for (const Proj& pr : p.projs) {
            if (pr.kind == ProjKind::Deref) {
                return false;
            }
            if (pr.kind == ProjKind::Index) {
                return true;
            }
        }
        return false;
    }

    // How a place reads in a message: `r.buf`, `*p`, `a[..]`.
    [[nodiscard]] std::string shown(const Place& p) const {
        std::string o = local_name(p.local);
        hir::TypeId t = b_->locals[p.local].type;
        for (const Proj& pr : p.projs) {
            switch (pr.kind) {
            case ProjKind::Deref:
                o.insert(0, "*");
                break;
            case ProjKind::Field:
                o += "." + field_name(t, pr.index);
                break;
            case ProjKind::VariantField:
                o += "'s payload";
                break;
            case ProjKind::Index:
                o += "[..]";
                break;
            }
            t = pr.type;
        }
        return o;
    }
    [[nodiscard]] std::string shown(const Path& path) const {
        const Place p{static_cast<LocalId>(path.front()), {}};
        const Body& b = *b_;
        hir::TypeId t = b.locals[p.local].type;
        std::string o = local_name(p.local);
        for (std::size_t i = 1; i < path.size(); ++i) {
            const bool field = (path[i] >> 62U) == 1;
            const auto index = static_cast<std::uint32_t>(path[i] & 0xffffffffU);
            o += field ? "." + field_name(t, index) : std::string("'s payload");
            t = next_type(t, path[i]);
        }
        return o;
    }
    [[nodiscard]] hir::TypeId next_type(hir::TypeId t, std::uint64_t encoded) const {
        const hir::Type& x = m_->types[m_->types.base(t)];
        const auto a = x.kind == hir::TypeKind::Adt ? m_->adts.find(x.def) : m_->adts.end();
        if (a == m_->adts.end()) {
            return t;
        }
        const auto index = static_cast<std::uint32_t>(encoded & 0xffffffffU);
        const auto variant = static_cast<std::uint32_t>((encoded >> 32U) & 0x3fffffffU);
        if ((encoded >> 62U) == 1 && index < a->second.fields.size()) {
            return a->second.fields[index].type;
        }
        if (variant < a->second.variants.size() &&
            index < a->second.variants[variant].payload.size()) {
            return a->second.variants[variant].payload[index];
        }
        return t;
    }
    [[nodiscard]] std::string field_name(hir::TypeId t, std::uint32_t i) const {
        const hir::Type& x = m_->types[m_->types.base(t)];
        const auto a = x.kind == hir::TypeKind::Adt ? m_->adts.find(x.def) : m_->adts.end();
        if (a == m_->adts.end() || i >= a->second.fields.size()) {
            return std::to_string(i);
        }
        return std::string(names_->str(a->second.fields[i].name));
    }
    [[nodiscard]] std::string local_name(LocalId l) const {
        const Local& k = b_->locals[l];
        if (l == 0) {
            return "the result";
        }
        return k.name.valid() ? std::string(names_->str(k.name)) : "this value";
    }

    const Body* b_;
    const hir::Module* m_;
    const Interner* names_;
    DiagSink* sink_;
    bool report_ = false;
    std::set<std::pair<std::uint32_t, int>> reported_; // (where, code): once each
    const Block* block_ = nullptr;                     // the block being read, for `refilled`
    std::size_t index_ = 0;                            // and the statement in it
    struct Vacated {
        Place place;
        std::size_t at = 0; // the statement of block_ that moved it
    };
    std::vector<Vacated> vacated_; // moved out of `*r` or `a[i]`, to be put back (KEEL-091)
};

} // namespace

bool is_copy(const hir::Module& module, hir::TypeId t) {
    std::set<DefId> seen;
    return copy(module, t, seen);
}

void check_moves(const Program& program, const hir::Module& module, const Interner& names,
                 DiagSink& sink) {
    for (const Body& b : program.bodies) {
        Moves(b, module, names, sink).run();
    }
}

} // namespace keel::own
