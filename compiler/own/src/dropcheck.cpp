// The drop checker (KEEL-073; docs/architecture/06-ownership.md section 12): an independent check
// of drop elaboration, on KIR lowered from the elaborated HIR. Law: each owned value is dropped or
// moved exactly once on every path, and never used after.
//
// It shares nothing with drops.cpp but hir::needs_drop, and asks the question differently:
//  - Where drops.cpp keeps one state per path with Maybe, this follows each combination of flag
//    values separately (a "world"), so in each world every part is plainly there or not, and a
//    drop behind a flag is checked exactly.
//  - Where drops.cpp reads HIR's structure (scopes, statements), this reads only KIR's control
//    flow: storage ends, returns, branches.
// In each world, at each statement: a value moved, dropped, borrowed or matched must be there;
// a value written must not be (it would be lost); nothing may still be there at the end of its
// storage or at a return (it would never be dropped). A payload moved out of an enum takes the
// enum apart: the enum is then gone, as drops.cpp gives such an arm every part.
#include "keel/own.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace keel::own {

// NOLINTBEGIN(misc-no-recursion): parts are trees as deep as their types
namespace {

enum class Has : std::uint8_t { No, Yes, TakenApart };

// What of a value is there: one answer, or one per field.
struct Part {
    Has has = Has::No;
    std::map<std::uint32_t, Part> fields;
    friend bool operator<(const Part& a, const Part& b) {
        return a.has != b.has ? a.has < b.has : a.fields < b.fields;
    }
    friend bool operator==(const Part& a, const Part& b) {
        return a.has == b.has && a.fields == b.fields;
    }
};

constexpr std::uint32_t kDeref = 0xFFFFFFFFU;
constexpr std::uint32_t kIndex = 0xFFFFFFFEU;

struct World {
    std::map<LocalId, Part> owned; // locals that need dropping
    std::map<std::pair<LocalId, std::vector<std::uint32_t>>, bool> away; // `*r`, `a[i]` dropped
    std::map<LocalId, bool> flags;
    friend bool operator<(const World& a, const World& b) {
        return std::tie(a.owned, a.away, a.flags) < std::tie(b.owned, b.away, b.flags);
    }
};

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class Checker {
  public:
    Checker(const Body& b, const hir::Module& m, const Interner& names,
            std::vector<std::string>& out)
        : b_(&b), m_(&m), names_(&names), out_(&out) {
        for (const hir::Function::DropFlag& f : b.fn->drop_flags) {
            for (LocalId i = 0; i < b.locals.size(); ++i) {
                if (b.locals[i].hir == f.flag) {
                    flags_.insert(i);
                }
            }
        }
    }

    void run() {
        std::vector<std::set<World>> entry(b_->blocks.size());
        World start;
        for (const LocalId p : b_->params) {
            if (needs(b_->locals[p].type)) {
                start.owned[p] = Part{Has::Yes, {}};
            }
        }
        entry[0].insert(start);
        std::vector<BlockId> work{0};
        std::size_t steps = 0;
        while (!work.empty() && problems_ == 0) {
            const BlockId id = work.back();
            work.pop_back();
            if (++steps > 100000) {
                problem(id, "too many paths to check");
                return;
            }
            for (World w : entry[id]) {
                block_ = id;
                for (const Stmt& s : b_->blocks[id].stmts) {
                    stmt(s, w);
                }
                for (auto& [to, next] : successors(b_->blocks[id].term, w)) {
                    if (to < entry.size() && entry[to].insert(next).second) {
                        if (entry[to].size() > 4096) {
                            problem(to, "too many paths to check");
                            return;
                        }
                        work.push_back(to);
                    }
                }
            }
        }
    }

  private:
    [[nodiscard]] bool needs(hir::TypeId t) const { return hir::needs_drop(*m_, t); }

    void problem(BlockId b, const std::string& what) {
        ++problems_;
        std::string fn = "a test";
        if (b_->fn != nullptr && b_->fn->name.valid()) {
            fn = "fn " + std::string(names_->str(b_->fn->name)) + b_->fn->instance;
        }
        out_->push_back(fn + ", bb" + std::to_string(b) + ": " + what);
    }
    void problem(const std::string& what) { problem(block_, what); }

    static std::string shown(const Place& p) {
        std::string s = "_" + std::to_string(p.local);
        for (const Proj& pr : p.projs) {
            switch (pr.kind) {
            case ProjKind::Deref:
                s.insert(0, "(*");
                s += ")";
                break;
            case ProjKind::Field:
                s += "." + std::to_string(pr.index);
                break;
            case ProjKind::Index:
                s += "[_" + std::to_string(pr.index_local) + "]";
                break;
            case ProjKind::VariantField:
                s += " as #" + std::to_string(pr.variant) + "." + std::to_string(pr.index);
                break;
            }
        }
        return s;
    }

    [[nodiscard]] hir::TypeId type_of(const Place& p) const {
        return p.projs.empty() ? b_->locals[p.local].type : p.projs.back().type;
    }

    // ---- Parts

    static bool any(const Part& p, Has h) {
        if (p.fields.empty()) {
            return p.has == h;
        }
        return std::ranges::any_of(p.fields, [&](const auto& f) { return any(f.second, h); });
    }
    static bool all(const Part& p, Has h) {
        if (p.fields.empty()) {
            return p.has == h;
        }
        return std::ranges::all_of(p.fields, [&](const auto& f) { return all(f.second, h); });
    }
    // The fields of a struct, for splitting a part.
    [[nodiscard]] std::size_t field_count(hir::TypeId t) const {
        const hir::Type& x = m_->types[m_->types.base(t)];
        if (x.kind != hir::TypeKind::Adt || !m_->adts.contains(x.def)) {
            return 0;
        }
        const hir::Adt& a = m_->adts.at(x.def);
        return a.is_enum ? 0 : a.fields.size();
    }
    // The part at a local's field path, split down to it (fields keep the answer they had).
    Part& at(World& w, LocalId l, const std::vector<std::uint32_t>& path,
             const std::vector<hir::TypeId>& types) {
        Part* p = &w.owned[l];
        hir::TypeId t = b_->locals[l].type;
        for (std::size_t i = 0; i < path.size(); ++i) {
            if (p->fields.empty()) {
                // Only the fields that need dropping are tracked: one that needs none holds
                // nothing that could be there or not, so a split value with a Copy field is still
                // whole (BUG-0066). No path reaches such a field: need(), gone() and write() return
                // first for a type that needs no drop, and every field on a path to one that does
                // needs dropping too.
                const std::size_t n = field_count(t);
                for (std::uint32_t f = 0; f < n; ++f) {
                    if (hir::field_needs_drop(*m_, t, f)) {
                        p->fields[f] = Part{p->has, {}};
                    }
                }
            }
            p = &p->fields[path[i]];
            t = types[i];
        }
        return *p;
    }

    // A place as a local and a field path, or as a remote place (through `*` or an index), and
    // whether it goes into an enum's payload (then the path stops at the enum).
    struct Where {
        LocalId local = 0;
        std::vector<std::uint32_t> path;
        std::vector<hir::TypeId> types;
        bool remote = false;
        bool payload = false;
    };
    static Where where(const Place& p) {
        Where w{p.local, {}, {}, false, false};
        for (const Proj& pr : p.projs) {
            if (w.payload) {
                break;
            }
            switch (pr.kind) {
            case ProjKind::Field:
                w.path.push_back(pr.index);
                w.types.push_back(pr.type);
                break;
            case ProjKind::VariantField:
                w.payload = true;
                break;
            case ProjKind::Deref:
                w.remote = true;
                w.path.push_back(kDeref);
                w.types.push_back(pr.type);
                break;
            case ProjKind::Index:
                w.remote = true;
                w.path.push_back(kIndex);
                w.types.push_back(pr.type);
                break;
            }
        }
        return w;
    }

    // ---- Effects

    // A value read where it must be there: moved (`take`), dropped, or only looked at.
    void need(World& w, const Place& p, const char* what) {
        if (!needs(type_of(p))) {
            return;
        }
        const Where here = where(p);
        if (here.remote) {
            const auto it = w.away.find({here.local, here.path});
            if (it != w.away.end() && it->second) {
                problem(std::string(what) + " `" + shown(p) + "`, which was dropped");
            }
            return;
        }
        const auto o = w.owned.find(here.local);
        if (o == w.owned.end()) {
            problem(std::string(what) + " `" + shown(p) + "`, which holds nothing");
            return;
        }
        const Part& part = at(w, here.local, here.path, here.types);
        if (here.payload && all(part, Has::TakenApart)) {
            return; // another payload of an enum being taken apart
        }
        if (!all(part, Has::Yes)) {
            problem(
                std::string(what) + " `" + shown(p) + "`, which " +
                (any(part, Has::No) ? "may have moved or been dropped" : "has been taken apart"));
        }
    }
    void gone(World& w, const Place& p) {
        if (!needs(type_of(p))) {
            return;
        }
        const Where here = where(p);
        if (here.remote) {
            w.away[{here.local, here.path}] = true;
            return;
        }
        if (!w.owned.contains(here.local)) {
            return;
        }
        at(w, here.local, here.path, here.types) =
            Part{here.payload ? Has::TakenApart : Has::No, {}};
    }
    void move(World& w, const Operand& o) {
        if (o.kind == OperandKind::Place) {
            need(w, o.place, "moves");
            gone(w, o.place);
        }
    }
    void write(World& w, const Place& p) {
        if (!needs(type_of(p))) {
            return;
        }
        const Where here = where(p);
        if (here.remote) {
            const auto it = w.away.find({here.local, here.path});
            if (it == w.away.end() || !it->second) {
                problem("writes `" + shown(p) + "` over a value never dropped");
            }
            w.away.erase({here.local, here.path});
            return;
        }
        Part& part = at(w, here.local, here.path, here.types);
        if (any(part, Has::Yes)) {
            problem("writes `" + shown(p) + "` over a value never dropped");
        }
        part = Part{Has::Yes, {}};
    }

    void stmt(const Stmt& s, World& w) {
        switch (s.kind) {
        case StmtKind::Assign: {
            const Rvalue& r = s.rvalue;
            if (r.kind == RvalueKind::Ref || r.kind == RvalueKind::Slice ||
                r.kind == RvalueKind::Len || r.kind == RvalueKind::Matches) {
                need(w, r.place, "uses");
            }
            for (const Operand& o : r.ops) {
                if (r.kind == RvalueKind::Use || r.kind == RvalueKind::Aggregate ||
                    r.kind == RvalueKind::Repeat) {
                    move(w, o);
                }
            }
            if (s.dest.projs.empty() && flags_.contains(s.dest.local) &&
                r.kind == RvalueKind::Use && r.ops.size() == 1 &&
                r.ops[0].kind == OperandKind::Const && r.ops[0].constant != nullptr &&
                r.ops[0].constant->kind == hir::ExprKind::Bool) {
                w.flags[s.dest.local] = r.ops[0].constant->value != 0;
            }
            write(w, s.dest);
            return;
        }
        case StmtKind::Call:
            for (const Operand& a : s.args) {
                move(w, a);
            }
            if (s.has_dest) {
                write(w, s.dest);
            }
            return;
        case StmtKind::Drop:
            need(w, s.dest, "drops");
            gone(w, s.dest);
            return;
        case StmtKind::StorageLive:
            if (needs(b_->locals[s.local].type)) {
                w.owned[s.local] = Part{Has::No, {}};
            }
            return;
        case StmtKind::StorageDead:
            if (const auto o = w.owned.find(s.local); o != w.owned.end()) {
                if (any(o->second, Has::Yes)) {
                    problem("`_" + std::to_string(s.local) +
                            "` ends still owning a value, never dropped");
                }
                w.owned.erase(o);
            }
            return;
        }
    }

    std::vector<std::pair<BlockId, World>> successors(const Terminator& t, World& w) {
        std::vector<std::pair<BlockId, World>> out;
        switch (t.kind) {
        case TermKind::Goto:
            out.emplace_back(t.target, w);
            break;
        case TermKind::Branch: {
            const bool flag = t.cond.kind == OperandKind::Place && t.cond.place.projs.empty() &&
                              flags_.contains(t.cond.place.local);
            const auto known = flag ? w.flags.find(t.cond.place.local) : w.flags.end();
            if (flag && known != w.flags.end()) {
                out.emplace_back(known->second ? t.target : t.other, w);
            } else {
                out.emplace_back(t.target, w);
                out.emplace_back(t.other, w);
            }
            break;
        }
        case TermKind::Return:
            for (const auto& [l, part] : w.owned) {
                if (l != 0 && any(part, Has::Yes)) {
                    problem("returns with `_" + std::to_string(l) +
                            "` still owning a value, never dropped");
                }
            }
            break;
        case TermKind::None:
        case TermKind::Unreachable:
            break;
        }
        return out;
    }

    const Body* b_;
    const hir::Module* m_;
    const Interner* names_;
    std::vector<std::string>* out_;
    std::set<LocalId> flags_;
    BlockId block_ = 0;
    std::size_t problems_ = 0;
};

} // namespace
// NOLINTEND(misc-no-recursion)

std::vector<std::string> check_drops(const Program& program, const hir::Module& module,
                                     const Interner& names) {
    std::vector<std::string> out;
    for (const Body& b : program.bodies) {
        if (b.fn != nullptr && b.fn->trusted) {
            continue; // std's trusted C (KEEL-074): no KIR of its own to check
        }
        Checker(b, module, names, out).run();
    }
    return out;
}

} // namespace keel::own
