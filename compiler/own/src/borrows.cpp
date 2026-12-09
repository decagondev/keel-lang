// Borrows (KEEL-072; keel-ownership(7) BORROWS, docs/architecture/06-ownership.md section 9).
//
//  1. Loans: each `&p` / `&mut p` (and slicing) in KIR lends a place. Which locals carry which
//     loans is found once per body, flow-insensitively: a reference copied, a reference taken
//     through one (a reborrow keeps the outer loan too), a second-class value built from one, a
//     payload bound from one, a call's result from its first reference argument.
//  2. Liveness: a backward dataflow of locals. A loan is live at a statement when a local that
//     carries it is live there: borrows end at their last use, not at the end of a block.
//  3. Conflicts: every access of a place (read, write, move, borrow) is checked against the live
//     loans of overlapping places (a reference's own loans are on what it points into):
//     O0002 (a borrow the loan forbids), O0003 (a use under a `&mut`), O0004 (a move or write
//     under a `&`).
//  4. The second-class rules: O0005 (a type with a reference as a field, a payload or an array
//     element) and O0006 (a returned reference not from the first reference parameter).
#include "keel/own.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <utility>

namespace keel::own {

namespace {

// NOLINTNEXTLINE(misc-no-recursion): as deep as the type
bool second(const hir::Module& m, hir::TypeId t, std::set<DefId>& seen) {
    const hir::Type& x = m.types[t];
    switch (x.kind) {
    case hir::TypeKind::Ref:
    case hir::TypeKind::Str:
        return true;
    case hir::TypeKind::Array:
    case hir::TypeKind::Slice:
    case hir::TypeKind::Refined:
        return second(m, x.params[0], seen);
    case hir::TypeKind::Adt: {
        const auto a = m.adts.find(x.def);
        if (a == m.adts.end() || !seen.insert(x.def).second) {
            return false;
        }
        bool any = false;
        // NOLINTNEXTLINE(misc-no-recursion): through second()
        const auto part = [&](hir::TypeId p) {
            const hir::Type& pt = m.types[p];
            const hir::TypeId concrete =
                pt.kind == hir::TypeKind::Param && pt.len < x.params.size() ? x.params[pt.len] : p;
            return second(m, concrete, seen);
        };
        for (const hir::AdtField& f : a->second.fields) {
            any = any || part(f.type);
        }
        for (const hir::AdtVariant& v : a->second.variants) {
            for (const hir::TypeId p : v.payload) {
                any = any || part(p);
            }
        }
        seen.erase(x.def);
        return any;
    }
    case hir::TypeKind::Unit:
    case hir::TypeKind::Never:
    case hir::TypeKind::Bool:
    case hir::TypeKind::Int:
    case hir::TypeKind::MathInt:
    case hir::TypeKind::Fn:
    case hir::TypeKind::Range:
    case hir::TypeKind::Seq:
    case hir::TypeKind::Set:
    case hir::TypeKind::Map:
    case hir::TypeKind::Const:
    case hir::TypeKind::Error:
    case hir::TypeKind::Opaque:
    case hir::TypeKind::Param:
    case hir::TypeKind::Ptr: // a raw pointer is a plain value: storable (keel-trusted(7))
        return false;
    }
    return false;
}

// An array, a Vec or a Box whose elements are second-class, anywhere inside t (O0005): each
// stores what it holds (keel-ownership(7) rule 4, KEEL-074).
// NOLINTNEXTLINE(misc-no-recursion)
bool stored_array(const hir::Module& m, hir::TypeId t) {
    const hir::Type& x = m.types[t];
    const auto a = x.kind == hir::TypeKind::Adt ? m.adts.find(x.def) : m.adts.end();
    if (x.kind == hir::TypeKind::Array ||
        (a != m.adts.end() && a->second.builtin != hir::Builtin::None && !x.params.empty())) {
        return is_second_class(m, x.params[0]) || stored_array(m, x.params[0]);
    }
    if (x.kind == hir::TypeKind::Ref || x.kind == hir::TypeKind::Slice ||
        x.kind == hir::TypeKind::Refined) {
        return stored_array(m, x.params[0]);
    }
    if (x.kind == hir::TypeKind::Adt) {
        for (const hir::TypeId p : x.params) {
            if (stored_array(m, p)) {
                return true;
            }
        }
    }
    return false;
}

// A place as a conflict path: its local, then each projection; an index is "any element".
using Path = std::vector<std::uint64_t>;
constexpr std::uint64_t kDeref = std::uint64_t{3} << 62U;
constexpr std::uint64_t kAnyElement = std::uint64_t{4} << 60U;

Path path_of(const Place& p) {
    Path out{p.local};
    for (const Proj& pr : p.projs) {
        switch (pr.kind) {
        case ProjKind::Deref:
            out.push_back(kDeref);
            break;
        case ProjKind::Index:
            out.push_back(kAnyElement);
            break;
        case ProjKind::Field:
            out.push_back((std::uint64_t{1} << 62U) | pr.index);
            break;
        case ProjKind::VariantField:
            out.push_back((std::uint64_t{2} << 62U) | (std::uint64_t{pr.variant} << 32U) |
                          pr.index);
            break;
        }
    }
    return out;
}

// Do two places share memory: one contains the other (elements are all one place)?
bool overlap(const Path& a, const Path& b) {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

struct Loan {
    Place place;
    Path path;
    bool is_mut = false;
    Span span;
};

enum class Access : std::uint8_t { Read, Move, Write, Share, Lend };

// An origin of what a local carries: a loan (its index), or a parameter's own borrow from the
// caller (kParam + its local).
constexpr std::size_t kParam = std::size_t{1} << 40U;

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): one body
class Borrows {
  public:
    Borrows(const Body& b, const hir::Module& m, const Interner& names, DiagSink& sink)
        : b_(&b), m_(&m), names_(&names), sink_(&sink) {}

    void run() {
        loans();
        carriers();
        liveness();
        for (std::size_t i = 0; i < b_->blocks.size(); ++i) {
            conflicts(static_cast<BlockId>(i));
        }
        first_source();
    }

  private:
    // ---- 1. Loans and what carries them

    [[nodiscard]] hir::TypeId type_of(const Place& p) const {
        return p.projs.empty() ? b_->locals[p.local].type : p.projs.back().type;
    }
    [[nodiscard]] bool second_class(hir::TypeId t) const { return is_second_class(*m_, t); }

    void loans() {
        for (const Block& bb : b_->blocks) {
            for (const Stmt& s : bb.stmts) {
                if (s.kind == StmtKind::Assign &&
                    (s.rvalue.kind == RvalueKind::Ref || s.rvalue.kind == RvalueKind::Slice)) {
                    loan_of_[&s] = loans_.size();
                    loans_.push_back(
                        {s.rvalue.place, path_of(s.rvalue.place), s.rvalue.is_mut, s.span});
                }
            }
        }
    }

    // What dest gets: the origins of a second-class place read into it.
    void flow(std::set<std::size_t>& into, const Operand& o) {
        if (o.kind == OperandKind::Place && second_class(type_of(o.place))) {
            const auto& from = carry_[o.place.local];
            into.insert(from.begin(), from.end());
        }
    }

    // What a statement's destination gets: the loan it makes (and, for a reborrow through a
    // reference, what that reference carries), or what the second-class values it reads carry.
    std::set<std::size_t> origins(const Stmt& s) {
        std::set<std::size_t> in;
        if (s.kind == StmtKind::Assign) {
            const Rvalue& r = s.rvalue;
            if (const auto l = loan_of_.find(&s); l != loan_of_.end()) {
                in.insert(l->second);
                const bool str = m_->types[b_->locals[r.place.local].type].kind ==
                                 hir::TypeKind::Str; // a str is a reference (KEEL-093)
                if (str || std::any_of(r.place.projs.begin(), r.place.projs.end(),
                                       [](const Proj& p) { return p.kind == ProjKind::Deref; })) {
                    const auto& outer = carry_[r.place.local];
                    in.insert(outer.begin(), outer.end());
                }
            } else if (r.kind == RvalueKind::Use || r.kind == RvalueKind::Aggregate ||
                       r.kind == RvalueKind::Cast || r.kind == RvalueKind::Repeat) {
                for (const Operand& o : r.ops) {
                    flow(in, o);
                }
            }
        } else if (s.kind == StmtKind::Call && s.has_dest && second_class(type_of(s.dest))) {
            // keel-ownership(7) rule 5: from the first reference argument
            for (const Operand& a : s.args) {
                if (a.kind == OperandKind::Place && second_class(type_of(a.place))) {
                    flow(in, a);
                    break;
                }
            }
        }
        return in;
    }

    void carriers() {
        carry_.assign(b_->locals.size(), {});
        for (const LocalId p : b_->params) {
            if (second_class(b_->locals[p].type)) {
                carry_[p].insert(kParam + p);
            }
        }
        bool changed = true;
        while (changed) {
            changed = false;
            for (const Block& bb : b_->blocks) {
                for (const Stmt& s : bb.stmts) {
                    const std::set<std::size_t> in = origins(s);
                    if (s.kind == StmtKind::Assign || (s.kind == StmtKind::Call && s.has_dest)) {
                        auto& to = carry_[s.dest.local];
                        const std::size_t before = to.size();
                        to.insert(in.begin(), in.end());
                        changed = changed || to.size() != before;
                    }
                }
            }
        }
    }

    // ---- 2. Liveness of locals

    // The locals a statement reads (its uses), and the one it defines as a whole, if any.
    static void reads(const Place& p, std::set<LocalId>& u) {
        u.insert(p.local);
        for (const Proj& pr : p.projs) {
            if (pr.kind == ProjKind::Index) {
                u.insert(pr.index_local);
            }
        }
    }
    static void reads(const Operand& o, std::set<LocalId>& u) {
        if (o.kind == OperandKind::Place) {
            reads(o.place, u);
        }
    }
    [[nodiscard]] static std::set<LocalId> uses(const Stmt& s) {
        std::set<LocalId> u;
        if (s.kind == StmtKind::Assign) {
            for (const Operand& o : s.rvalue.ops) {
                reads(o, u);
            }
            if (s.rvalue.kind == RvalueKind::Ref || s.rvalue.kind == RvalueKind::Slice ||
                s.rvalue.kind == RvalueKind::Len || s.rvalue.kind == RvalueKind::Matches) {
                reads(s.rvalue.place, u);
            }
        } else if (s.kind == StmtKind::Call) {
            reads(s.callee, u);
            for (const Operand& a : s.args) {
                reads(a, u);
            }
        }
        if ((s.kind == StmtKind::Assign || (s.kind == StmtKind::Call && s.has_dest)) &&
            !s.dest.projs.empty()) {
            reads(s.dest, u); // a write into part of a local keeps it (and reads a reference)
        }
        return u;
    }
    static std::optional<LocalId> defines(const Stmt& s) {
        if ((s.kind == StmtKind::Assign || (s.kind == StmtKind::Call && s.has_dest)) &&
            s.dest.projs.empty()) {
            return s.dest.local;
        }
        return std::nullopt;
    }

    void liveness() {
        const std::size_t n = b_->blocks.size();
        live_out_.assign(n, {});
        std::vector<std::set<LocalId>> live_in(n);
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t i = n; i-- > 0;) {
                std::set<LocalId> out;
                const Terminator& t = b_->blocks[i].term;
                if (t.kind == TermKind::Goto || t.kind == TermKind::Branch) {
                    out.insert(live_in[t.target].begin(), live_in[t.target].end());
                }
                if (t.kind == TermKind::Branch) {
                    out.insert(live_in[t.other].begin(), live_in[t.other].end());
                }
                live_out_[i] = out;
                std::set<LocalId> in = before_term(b_->blocks[i], out);
                const auto& stmts = b_->blocks[i].stmts;
                for (const Stmt& st : std::views::reverse(stmts)) {
                    in = step_back(st, in);
                }
                if (in != live_in[i]) {
                    live_in[i] = std::move(in);
                    changed = true;
                }
            }
        }
    }
    static std::set<LocalId> before_term(const Block& bb, std::set<LocalId> out) {
        if (bb.term.kind == TermKind::Branch && bb.term.cond.kind == OperandKind::Place) {
            out.insert(bb.term.cond.place.local);
        }
        if (bb.term.kind == TermKind::Return) {
            out.insert(0); // the result is read by the caller
        }
        return out;
    }
    [[nodiscard]] static std::set<LocalId> step_back(const Stmt& s, std::set<LocalId> live) {
        if (const auto d = defines(s)) {
            live.erase(*d);
        }
        const auto u = uses(s);
        live.insert(u.begin(), u.end());
        return live;
    }

    // ---- 3. Conflicts

    void conflicts(BlockId id) {
        const Block& bb = b_->blocks[id];
        // live before each statement, from the end of the block backwards
        std::vector<std::set<LocalId>> before(bb.stmts.size() + 1);
        before[bb.stmts.size()] = before_term(bb, live_out_[id]);
        for (std::size_t i = bb.stmts.size(); i-- > 0;) {
            before[i] = step_back(bb.stmts[i], before[i + 1]);
        }
        for (std::size_t i = 0; i < bb.stmts.size(); ++i) {
            const std::set<std::size_t> live = live_loans(before[i]);
            stmt(bb.stmts[i], live);
        }
        if (bb.term.kind == TermKind::Branch && bb.term.cond.kind == OperandKind::Place) {
            access(bb.term.cond.place, Access::Read, live_loans(before[bb.stmts.size()]),
                   bb.term.cond.span.file.valid() ? bb.term.cond.span : bb.term.span);
        }
    }

    [[nodiscard]] std::set<std::size_t> live_loans(const std::set<LocalId>& live) const {
        std::set<std::size_t> out;
        for (const LocalId l : live) {
            for (const std::size_t o : carry_[l]) {
                if (o < kParam) {
                    out.insert(o);
                }
            }
        }
        return out;
    }

    void stmt(const Stmt& s, const std::set<std::size_t>& live) {
        switch (s.kind) {
        case StmtKind::Assign: {
            const Rvalue& r = s.rvalue;
            for (const Operand& o : r.ops) {
                operand(o,
                        r.kind == RvalueKind::Use || r.kind == RvalueKind::Aggregate ||
                            r.kind == RvalueKind::Repeat,
                        live, s.span);
            }
            if (r.kind == RvalueKind::Ref || r.kind == RvalueKind::Slice) {
                access(r.place, r.is_mut ? Access::Lend : Access::Share, live, s.span);
            } else if (r.kind == RvalueKind::Len || r.kind == RvalueKind::Matches) {
                access(r.place, Access::Read, live, s.span);
            }
            access(s.dest, Access::Write, live, s.span);
            return;
        }
        case StmtKind::Call:
            for (const Operand& a : s.args) {
                operand(a, true, live, s.span);
            }
            if (s.has_dest) {
                access(s.dest, Access::Write, live, s.span);
            }
            return;
        case StmtKind::Drop: // elaborated code (KEEL-073): `drop` takes it `&mut`
            access(s.dest, Access::Lend, live, s.span);
            return;
        case StmtKind::StorageLive:
        case StmtKind::StorageDead:
            return;
        }
    }

    void operand(const Operand& o, bool may_move, const std::set<std::size_t>& live, Span span) {
        if (o.kind != OperandKind::Place) {
            return;
        }
        const Span at = o.span.file.valid() ? o.span : span;
        const hir::Type& t = m_->types[m_->types.base(type_of(o.place))];
        if (may_move && t.kind == hir::TypeKind::Ref && t.is_mut) {
            // passing or copying `r: &mut T` lends `*r` again (BUG-0037): not under `&*r`
            Place pointee = o.place;
            pointee.projs.push_back({ProjKind::Deref, 0, 0, 0, t.params[0]});
            access(pointee, Access::Lend, live, at);
            return;
        }
        const bool moves =
            may_move && !is_copy(*m_, type_of(o.place)) && t.kind != hir::TypeKind::Ref;
        access(o.place, moves ? Access::Move : Access::Read, live, at);
    }

    // An access of p against the live loans of overlapping places. A reference's own loans are
    // on what it points into, a path rooted elsewhere, so using the reference (`*r = 1`) never
    // overlaps them: what they allow needs no special case.
    void access(const Place& p, Access kind, const std::set<std::size_t>& live, Span span) {
        for (const Proj& pr : p.projs) {
            if (pr.kind == ProjKind::Index) { // the index is read too
                against(Place{pr.index_local, {}}, Access::Read, live, span);
            }
        }
        against(p, kind, live, span);
    }

    void against(const Place& p, Access kind, const std::set<std::size_t>& live, Span span) {
        const Path path = path_of(p);
        for (const std::size_t k : live) {
            const Loan& loan = loans_[k];
            if (!overlap(path, loan.path)) {
                continue;
            }
            if (!loan.is_mut && (kind == Access::Read || kind == Access::Share)) {
                continue; // shared with shared
            }
            report(p, kind, k, span);
            return;
        }
    }

    static std::string verb(Access kind) {
        switch (kind) {
        case Access::Move:
            return "moved here";
        case Access::Write:
            return "assigned here";
        case Access::Read:
            return "used here";
        case Access::Share:
        case Access::Lend:
            return "borrowed here";
        }
        return "here";
    }

    // Each loan's first conflict only: the ones after it are the same mistake.
    void report(const Place& p, Access kind, std::size_t k, Span span) {
        const Loan& loan = loans_[k];
        if (!conflicted_.insert(k).second) {
            return;
        }
        Code code = Code::O0003;
        std::string what;
        const std::string name = shown(p);
        const std::string loaned = shown(loan.place);
        const std::string other = loaned == name ? std::string("it") : "`" + loaned + "`";
        if (kind == Access::Share || kind == Access::Lend) {
            code = Code::O0002;
            what = std::string("cannot borrow `") + name + "`" +
                   (kind == Access::Lend ? " as `&mut`" : "") + ": " + other + " is " +
                   (loan.is_mut ? "mutably " : "") + "borrowed";
        } else if (loan.is_mut) {
            code = Code::O0003;
            what = "`" + name + "` is used while " + other + " is mutably borrowed";
        } else {
            code = Code::O0004;
            what = std::string("`") + name + "` is " +
                   (kind == Access::Move ? "moved" : "assigned to") + " while " + other +
                   " is borrowed";
        }
        if (!reported_.insert({span.lo, static_cast<int>(code)}).second) {
            return;
        }
        Diagnostic d(code, span, what);
        d.with_label(span, verb(kind));
        d.with_label(loan.span, std::string(loan.is_mut ? "`&mut` " : "`&` ") + "loan of `" +
                                    loaned + "` here, still in use");
        d.with_help("a loan lasts until the last use of its reference: finish with it first, or "
                    "use it instead (keel-ownership(7) BORROWS)");
        note_instance(d, *b_, *names_);
        sink_->report(std::move(d));
    }

    // ---- 4. Rule 5: a second-class result borrows from the first reference parameter only

    void first_source() {
        if (!second_class(b_->locals[0].type)) {
            return;
        }
        std::optional<LocalId> first;
        for (const LocalId p : b_->params) {
            if (second_class(b_->locals[p].type)) {
                first = p;
                break;
            }
        }
        const Span at = b_->fn != nullptr ? b_->fn->span : Span{};
        for (const std::size_t o : carry_[0]) {
            if (o >= kParam) {
                const auto p = static_cast<LocalId>(o - kParam);
                if (first && p == *first) {
                    continue;
                }
                o0006(at,
                      "returns what `" + local_name(p) + "` borrows, " +
                          (first ? "not `" + local_name(*first) + "`, the first reference parameter"
                                 : std::string("but the function has no reference parameter")));
                continue;
            }
            const Loan& loan = loans_[o];
            const bool deref = through(loan);
            // through the first parameter itself, or through a local reference that borrows
            // only from it (`let rest = s[a..s.len]; rest[0..b]`)
            const auto& via = carry_[loan.place.local];
            const bool from_first =
                first && !via.empty() && std::all_of(via.begin(), via.end(), [&](std::size_t c) {
                    return c == kParam + *first ||
                           (c < kParam && loans_[c].place.local == *first && through(loans_[c]));
                });
            const bool through_first = first && deref && (loan.place.local == *first || from_first);
            if (through_first) {
                continue;
            }
            // through another reference parameter, or the memory of this call (a local, a value)
            const bool through = deref;
            o0006(loan.span, "returns a reference to `" + shown(loan.place) + "`, " +
                                 (through ? std::string("which does not come from the first "
                                                        "reference parameter")
                                          : std::string("which lives only as long as this call")));
        }
    }

    // A loan of what a reference points at, not of the reference itself: through `*`, or of a
    // str, which is itself a reference (KEEL-093).
    [[nodiscard]] bool through(const Loan& loan) const {
        return m_->types[b_->locals[loan.place.local].type].kind == hir::TypeKind::Str ||
               (!loan.place.projs.empty() && loan.place.projs.front().kind == ProjKind::Deref);
    }

    void o0006(Span span, const std::string& what) {
        if (said_o0006_) {
            return; // one per function: the rest are the same mistake
        }
        said_o0006_ = true;
        Diagnostic d(Code::O0006, span, "this function " + what);
        d.with_label(span, "the result borrows from here");
        d.with_help("a returned reference must borrow from the first reference parameter "
                    "(keel-ownership(7) BORROWS): reorder the parameters, or return an index or "
                    "an owned value");
        note_instance(d, *b_, *names_);
        sink_->report(std::move(d));
    }

    // ---- Names

    [[nodiscard]] std::string local_name(LocalId l) const {
        const Local& k = b_->locals[l];
        if (l == 0) {
            return "the result";
        }
        return k.name.valid() ? std::string(names_->str(k.name)) : "a temporary";
    }
    [[nodiscard]] std::string shown(const Place& p) const {
        std::string o = local_name(p.local);
        hir::TypeId t = b_->locals[p.local].type;
        bool deref = false; // a deref not yet shown: `*r`, unless a field follows
        for (const Proj& pr : p.projs) {
            if (deref && pr.kind != ProjKind::Field && pr.kind != ProjKind::Index) {
                o.insert(0, "*");
                deref = false;
            }
            switch (pr.kind) {
            case ProjKind::Deref:
                deref = true;
                break;
            case ProjKind::Field: {
                deref = false; // `(*b).a` is written `b.a`
                const hir::Type& x = m_->types[m_->types.base(t)];
                const auto a = x.kind == hir::TypeKind::Adt ? m_->adts.find(x.def) : m_->adts.end();
                o += "." + (a != m_->adts.end() && pr.index < a->second.fields.size()
                                ? std::string(names_->str(a->second.fields[pr.index].name))
                                : std::to_string(pr.index));
                break;
            }
            case ProjKind::VariantField:
                o += "'s payload";
                break;
            case ProjKind::Index:
                deref = false; // `(*a)[i]` is written `a[i]`
                o += "[..]";
                break;
            }
            t = pr.type;
        }
        if (deref) {
            o.insert(0, "*");
        }
        return o;
    }

    const Body* b_;
    const hir::Module* m_;
    const Interner* names_;
    DiagSink* sink_;
    std::vector<Loan> loans_;
    std::map<const Stmt*, std::size_t> loan_of_;
    std::vector<std::set<std::size_t>> carry_; // per local: the loans (and params) it carries
    std::vector<std::set<LocalId>> live_out_;  // per block
    std::set<std::pair<std::uint32_t, int>> reported_;
    std::set<std::size_t> conflicted_; // the loans already reported
    bool said_o0006_ = false;
};

} // namespace

bool is_second_class(const hir::Module& module, hir::TypeId t) {
    std::set<DefId> seen;
    return second(module, t, seen);
}

namespace {

using Report = std::function<void(Span, const std::string&)>;

// O0005 on declarations: a struct field or an enum payload whose type is second-class.
void declarations(const hir::Module& module, const Report& o0005) {
    for (const auto& [def, a] : module.adts) {
        for (const hir::AdtField& f : a.fields) {
            if (is_second_class(module, f.type) || stored_array(module, f.type)) {
                o0005(f.span,
                      "a field of a struct cannot hold `" + module.types.name(f.type) + "`");
            }
        }
        for (const hir::AdtVariant& v : a.variants) {
            for (std::size_t i = 0; i < v.payload.size() && i < v.payload_spans.size(); ++i) {
                if (is_second_class(module, v.payload[i]) || stored_array(module, v.payload[i])) {
                    o0005(v.payload_spans[i], "a payload of an enum cannot hold `" +
                                                  module.types.name(v.payload[i]) + "`");
                }
            }
        }
    }
}

// O0005 in a body: an array type with second-class elements, once per type, where it first is.
void arrays(const Body& b, const hir::Module& module, const Report& o0005) {
    std::set<hir::TypeId> seen;
    for (std::size_t l = 1; l < b.locals.size(); ++l) {
        const hir::TypeId t = b.locals[l].type;
        if (stored_array(module, t) && seen.insert(t).second) {
            o0005(b.locals[l].span, "an array, a Vec or a Box cannot hold a reference: `" +
                                        module.types.name(t) + "`");
        }
    }
}

} // namespace

void check_borrows(const Program& program, const hir::Module& module, const Interner& names,
                   DiagSink& sink) {
    std::set<std::pair<std::uint32_t, std::uint64_t>> said; // O0005: once per place in the source
    const Report o0005 = [&](Span at, const std::string& what) {
        if (!said.insert({at.lo, static_cast<std::uint64_t>(at.file.raw())}).second) {
            return;
        }
        Diagnostic d(Code::O0005, at, what);
        d.with_label(at, "a type with a reference in it");
        d.with_help("references are second-class: store an index or an owned value instead "
                    "(keel-ownership(7) PATTERNS FOR WHAT YOU CANNOT STORE)");
        sink.report(std::move(d));
    };
    declarations(module, o0005);
    for (const Body& b : program.bodies) {
        arrays(b, module, o0005);
        Borrows(b, module, names, sink).run();
    }
}

} // namespace keel::own
