// The aliasing validator (KEEL-075; docs/architecture/06-ownership.md section 10): a second,
// independent check of the no-aliasing invariant, run on programs the borrow checker accepted.
//
// It shares no code with borrows.cpp beyond the language's own type rules (is_copy,
// is_second_class), and computes the same question differently:
//  - What a local holds is a forward, flow-sensitive dataflow (a whole assignment replaces what
//    a local held; a jump joins), where the checker keeps one set per local for the whole body.
//  - Whether a local is still used is asked of each access by a forward search to a later read,
//    where the checker solves a backward fixpoint once.
//  - Places overlap when one is a prefix of the other, compared projection by projection.
// Its live loans are therefore a subset of the checker's, so it accepts all the checker accepts
// (law: checker accepts => validator accepts); what it does report is a checker bug.
#include "keel/own.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace keel::own {

namespace {

bool same_step(const Proj& a, const Proj& b) {
    if (a.kind != b.kind) {
        return false;
    }
    switch (a.kind) {
    case ProjKind::Deref:
    case ProjKind::Index: // every element is the one place
        return true;
    case ProjKind::Field:
        return a.index == b.index;
    case ProjKind::VariantField:
        return a.variant == b.variant && a.index == b.index;
    }
    return false;
}

// Do two places share memory: is one a prefix of the other?
bool overlaps(const Place& a, const Place& b) {
    if (a.local != b.local) {
        return false;
    }
    const std::size_t n = std::min(a.projs.size(), b.projs.size());
    for (std::size_t i = 0; i < n; ++i) {
        if (!same_step(a.projs[i], b.projs[i])) {
            return false;
        }
    }
    return true;
}

enum class Use : std::uint8_t { Read, Move, Write, Share, Lend };

struct Access {
    Place place;
    Use use = Use::Read;
    Span span;
};

using Holds = std::vector<std::set<std::size_t>>; // per local: the loans its value may hold

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): one body
class Aliasing {
  public:
    Aliasing(const Body& b, const hir::Module& m, std::vector<AliasProblem>& out)
        : b_(&b), m_(&m), out_(&out) {}

    void run() {
        for (const Block& bb : b_->blocks) {
            for (const Stmt& s : bb.stmts) {
                if (s.kind == StmtKind::Assign &&
                    (s.rvalue.kind == RvalueKind::Ref || s.rvalue.kind == RvalueKind::Slice)) {
                    loan_[&s] = loans_.size();
                    loans_.push_back(&s);
                }
            }
        }
        forward();
        for (std::size_t id = 0; id < b_->blocks.size(); ++id) {
            if (reached_[id]) {
                check(static_cast<BlockId>(id));
            }
        }
    }

  private:
    [[nodiscard]] hir::TypeId type(const Place& p) const {
        return p.projs.empty() ? b_->locals[p.local].type : p.projs.back().type;
    }
    [[nodiscard]] bool has_ref(const Place& p) const { return is_second_class(*m_, type(p)); }

    // ---- What each local holds, forwards

    void add(std::set<std::size_t>& in, const Operand& o, const Holds& h) const {
        if (o.kind == OperandKind::Place && has_ref(o.place)) {
            in.insert(h[o.place.local].begin(), h[o.place.local].end());
        }
    }

    // The loans a statement's destination gets: its own loan (and, through a reference, what that
    // holds), what the second-class values it copies hold, or a call's first reference argument's.
    [[nodiscard]] std::set<std::size_t> made(const Stmt& s, const Holds& h) const {
        std::set<std::size_t> in;
        if (s.kind == StmtKind::Call) {
            if (!has_ref(s.dest)) {
                return in;
            }
            for (const Operand& a : s.args) { // keel-ownership(7): from the first reference
                if (a.kind == OperandKind::Place && has_ref(a.place)) {
                    add(in, a, h);
                    break;
                }
            }
            return in;
        }
        const Rvalue& r = s.rvalue;
        if (const auto k = loan_.find(&s); k != loan_.end()) {
            in.insert(k->second);
            const bool reborrow =
                std::any_of(r.place.projs.begin(), r.place.projs.end(),
                            [](const Proj& p) { return p.kind == ProjKind::Deref; });
            if (reborrow) { // the outer loans last as long
                in.insert(h[r.place.local].begin(), h[r.place.local].end());
            }
        } else if (r.kind == RvalueKind::Use || r.kind == RvalueKind::Aggregate ||
                   r.kind == RvalueKind::Cast || r.kind == RvalueKind::Repeat) {
            for (const Operand& o : r.ops) {
                add(in, o, h);
            }
        }
        return in;
    }

    // (After `StorageDead`, the search for later uses stops: nothing to do here.)
    void transfer(const Stmt& s, Holds& h) const {
        if (s.kind != StmtKind::Assign && (s.kind != StmtKind::Call || !s.has_dest)) {
            return;
        }
        std::set<std::size_t> in = made(s, h);
        auto& to = h[s.dest.local];
        if (s.dest.projs.empty()) {
            to = std::move(in);
        } else {
            to.insert(in.begin(), in.end());
        }
    }

    void forward() {
        const std::size_t n = b_->blocks.size();
        entry_.assign(n, Holds(b_->locals.size()));
        reached_.assign(n, false);
        reached_[0] = true;
        std::vector<BlockId> work{0};
        while (!work.empty()) {
            const BlockId id = work.back();
            work.pop_back();
            Holds h = entry_[id];
            for (const Stmt& s : b_->blocks[id].stmts) {
                transfer(s, h);
            }
            const Terminator& t = b_->blocks[id].term;
            std::vector<BlockId> next;
            if (t.kind == TermKind::Goto || t.kind == TermKind::Branch) {
                next.push_back(t.target);
            }
            if (t.kind == TermKind::Branch) {
                next.push_back(t.other);
            }
            for (const BlockId s : next) {
                bool grew = !reached_[s];
                reached_[s] = true;
                for (std::size_t l = 0; l < h.size(); ++l) {
                    const std::size_t before = entry_[s][l].size();
                    entry_[s][l].insert(h[l].begin(), h[l].end());
                    grew = grew || entry_[s][l].size() != before;
                }
                if (grew) {
                    work.push_back(s);
                }
            }
        }
    }

    // ---- Is a local read again before its value is replaced?

    static bool reads(const Place& p, LocalId l) {
        if (p.local == l) {
            return true;
        }
        return std::any_of(p.projs.begin(), p.projs.end(), [&](const Proj& pr) {
            return pr.kind == ProjKind::Index && pr.index_local == l;
        });
    }
    static bool reads(const Operand& o, LocalId l) {
        return o.kind == OperandKind::Place && reads(o.place, l);
    }
    static bool reads(const Stmt& s, LocalId l) {
        if (s.kind == StmtKind::Assign) {
            const Rvalue& r = s.rvalue;
            if (std::any_of(r.ops.begin(), r.ops.end(),
                            [&](const Operand& o) { return reads(o, l); })) {
                return true;
            }
            if ((r.kind == RvalueKind::Ref || r.kind == RvalueKind::Slice ||
                 r.kind == RvalueKind::Len || r.kind == RvalueKind::Matches) &&
                reads(r.place, l)) {
                return true;
            }
        } else if (s.kind == StmtKind::Call) {
            if (reads(s.callee, l) || std::any_of(s.args.begin(), s.args.end(),
                                                  [&](const Operand& o) { return reads(o, l); })) {
                return true;
            }
        } else {
            return false;
        }
        const bool writes = s.kind == StmtKind::Assign || s.has_dest;
        // a write into part of a local (through a reference, or a field) uses it; an index in a
        // destination is read
        return writes && (s.dest.projs.empty() ? false : reads(s.dest, l));
    }
    static bool replaces(const Stmt& s, LocalId l) {
        if (s.kind == StmtKind::StorageDead) {
            return s.local == l;
        }
        const bool writes = s.kind == StmtKind::Assign || (s.kind == StmtKind::Call && s.has_dest);
        return writes && s.dest.local == l && s.dest.projs.empty();
    }

    // From statement `from` of block `id` on: a read of l on some path, before l is replaced?
    [[nodiscard]] bool used_later(BlockId id, std::size_t from, LocalId l) const {
        std::vector<std::pair<BlockId, std::size_t>> work{{id, from}};
        std::vector<bool> seen(b_->blocks.size(), false);
        while (!work.empty()) {
            const auto [at, i0] = work.back();
            work.pop_back();
            const Block& bb = b_->blocks[at];
            bool cut = false;
            for (std::size_t i = i0; i < bb.stmts.size(); ++i) {
                if (reads(bb.stmts[i], l)) {
                    return true;
                }
                if (replaces(bb.stmts[i], l)) {
                    cut = true;
                    break;
                }
            }
            if (cut) {
                continue;
            }
            const Terminator& t = bb.term;
            // (a branch reads its condition, a bool, which holds no loan)
            if (t.kind == TermKind::Return && l == 0) {
                return true; // the caller reads the result (KEEL-073 puts drops before the return)
            }
            for (const BlockId s : {t.target, t.other}) {
                const bool jumps =
                    t.kind == TermKind::Branch || (t.kind == TermKind::Goto && s == t.target);
                if (jumps && !seen[s]) {
                    seen[s] = true;
                    work.emplace_back(s, 0);
                }
            }
        }
        return false;
    }

    // ---- Accesses against live loans

    void operand(const Operand& o, bool may_move, Span span, std::vector<Access>& out) const {
        if (o.kind != OperandKind::Place) {
            return;
        }
        const bool moves = may_move && !is_copy(*m_, type(o.place));
        out.push_back(
            {o.place, moves ? Use::Move : Use::Read, o.span.file.valid() ? o.span : span});
    }

    [[nodiscard]] std::vector<Access> accesses(const Stmt& s) const {
        std::vector<Access> out;
        if (s.kind == StmtKind::Assign) {
            const Rvalue& r = s.rvalue;
            const bool moves = r.kind == RvalueKind::Use || r.kind == RvalueKind::Aggregate ||
                               r.kind == RvalueKind::Repeat;
            for (const Operand& o : r.ops) {
                operand(o, moves, s.span, out);
            }
            if (r.kind == RvalueKind::Ref || r.kind == RvalueKind::Slice) {
                out.push_back({r.place, r.is_mut ? Use::Lend : Use::Share, s.span});
            } else if (r.kind == RvalueKind::Len || r.kind == RvalueKind::Matches) {
                out.push_back({r.place, Use::Read, s.span});
            }
            out.push_back({s.dest, Use::Write, s.span});
        } else if (s.kind == StmtKind::Call) {
            for (const Operand& a : s.args) {
                operand(a, true, s.span, out);
            }
            if (s.has_dest) {
                out.push_back({s.dest, Use::Write, s.span});
            }
        }
        // every index is read
        const std::size_t n = out.size();
        for (std::size_t i = 0; i < n; ++i) {
            for (const Proj& p : out[i].place.projs) {
                if (p.kind == ProjKind::Index) {
                    out.push_back({Place{p.index_local, {}}, Use::Read, out[i].span});
                }
            }
        }
        return out;
    }

    // The loans live before statement `i` of block `id`: held by a local read again later.
    [[nodiscard]] std::set<std::size_t> live(BlockId id, std::size_t i, const Holds& h) const {
        std::set<std::size_t> out;
        for (std::size_t l = 0; l < h.size(); ++l) {
            if (!h[l].empty() && used_later(id, i, static_cast<LocalId>(l))) {
                out.insert(h[l].begin(), h[l].end());
            }
        }
        return out;
    }

    void against(const Access& a, const std::set<std::size_t>& live) {
        for (const std::size_t k : live) {
            const Stmt& loan = *loans_[k];
            if (!overlaps(a.place, loan.rvalue.place)) {
                continue;
            }
            const bool shared = !loan.rvalue.is_mut;
            if (shared && (a.use == Use::Read || a.use == Use::Share)) {
                continue;
            }
            out_->push_back({a.span, loan.span,
                             std::string(name(a.use)) + " under a live " +
                                 (shared ? "`&`" : "`&mut`") + " loan"});
            return;
        }
    }

    static const char* name(Use u) {
        switch (u) {
        case Use::Read:
            return "a read";
        case Use::Move:
            return "a move";
        case Use::Write:
            return "a write";
        case Use::Share:
            return "a `&` borrow";
        case Use::Lend:
            return "a `&mut` borrow";
        }
        return "an access";
    }

    void check(BlockId id) {
        Holds h = entry_[id];
        const Block& bb = b_->blocks[id];
        for (std::size_t i = 0; i < bb.stmts.size(); ++i) {
            const std::set<std::size_t> now = live(id, i, h);
            if (!now.empty()) {
                for (const Access& a : accesses(bb.stmts[i])) {
                    against(a, now);
                }
            }
            transfer(bb.stmts[i], h);
        }
        if (bb.term.kind == TermKind::Branch && bb.term.cond.kind == OperandKind::Place) {
            against({bb.term.cond.place, Use::Read, bb.term.span}, live(id, bb.stmts.size(), h));
        }
    }

    const Body* b_;
    const hir::Module* m_;
    std::vector<AliasProblem>* out_;
    std::vector<const Stmt*> loans_;
    std::map<const Stmt*, std::size_t> loan_;
    std::vector<Holds> entry_; // per block: what each local holds on entry
    std::vector<bool> reached_;
};

} // namespace

std::vector<AliasProblem> check_aliasing(const Program& program, const hir::Module& module) {
    std::vector<AliasProblem> out;
    for (const Body& b : program.bodies) {
        const std::size_t before = out.size();
        Aliasing(b, module, out).run();
        for (std::size_t i = before; i < out.size(); ++i) {
            out[i].function = b.fn;
        }
    }
    return out;
}

} // namespace keel::own
