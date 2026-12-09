// Includes its own public header first, which proves the header is self-contained.
#include "keel/own.h"

#include <algorithm>
#include <map>
#include <optional>
#include <ranges>
#include <utility>

// KIR lowering (KEEL-070; docs/architecture/06-ownership.md section 7). The exec code of each
// function becomes basic blocks: an expression is computed into operands, left to right, each part
// that is not already a place going into a temporary first, so every statement reads places and
// constants only. Control flow (if, &&, ||, match, while, break, continue, return) becomes jumps.
// Every way out of a scope ends the storage of the named locals it declared, so drop elaboration
// (KEEL-073) sees each exit.

namespace keel::own {

namespace {

using hir::ExprKind;

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): one body
class Lowerer {
  public:
    Lowerer(const hir::Module& m, const hir::Function& f) : m_(&m), f_(&f) {}

    Body run() {
        body_.fn = f_;
        Local ret;
        ret.type = f_->ret;
        ret.span = f_->span;
        body_.locals.push_back(ret);
        for (const hir::LocalId p : f_->params) {
            body_.params.push_back(named(p));
        }
        cur_ = new_block();
        scopes_.emplace_back();
        if (f_->body != nullptr) {
            const Operand v = value(*f_->body);
            if (!unit(f_->ret) && !dead_) {
                assign(Place{0, {}}, use(v), f_->body->span);
            }
        }
        exit_scopes(0, f_->span);
        terminate({TermKind::Return, {}, 0, 0, f_->span});
        body_.blocks.pop_back(); // the one terminate() began: nothing follows the last return
        spare_.pop_back();
        // The blocks begun after a return, a break or a call that never returns, which no jump
        // reached: nothing runs there.
        for (const BlockId b : spare_) {
            if (body_.blocks[b].term.kind == TermKind::None) {
                body_.blocks[b].term.kind = TermKind::Unreachable;
            }
        }
        prune();
        return std::move(body_);
    }

    // Only the blocks reachable from bb0, in their order, renumbered: dead code is not checked
    // (it never runs) and the dump stays readable.
    void prune() {
        std::vector<bool> seen(body_.blocks.size(), false);
        std::vector<BlockId> work{0};
        seen[0] = true;
        while (!work.empty()) {
            const Terminator& t = body_.blocks[work.back()].term;
            work.pop_back();
            const auto reach = [&](BlockId b) {
                if (!seen[b]) {
                    seen[b] = true;
                    work.push_back(b);
                }
            };
            if (t.kind == TermKind::Goto || t.kind == TermKind::Branch) {
                reach(t.target);
            }
            if (t.kind == TermKind::Branch) {
                reach(t.other);
            }
        }
        std::vector<BlockId> renumber(body_.blocks.size(), 0);
        std::vector<Block> kept;
        for (std::size_t i = 0; i < body_.blocks.size(); ++i) {
            if (seen[i]) {
                renumber[i] = static_cast<BlockId>(kept.size());
                kept.push_back(std::move(body_.blocks[i]));
            }
        }
        for (Block& b : kept) {
            b.term.target = renumber[b.term.target];
            b.term.other = renumber[b.term.other];
        }
        body_.blocks = std::move(kept);
    }

  private:
    // ---- Locals, blocks, statements

    [[nodiscard]] const hir::Type& ty(hir::TypeId t) const { return m_->types[t]; }
    [[nodiscard]] bool unit(hir::TypeId t) const {
        const hir::TypeKind k = ty(t).kind;
        return k == hir::TypeKind::Unit || k == hir::TypeKind::Never;
    }

    // The KIR local of a HIR local, made on first sight.
    LocalId named(hir::LocalId id) {
        if (const auto it = locals_.find(id); it != locals_.end()) {
            return it->second;
        }
        const hir::Local& l = (*m_)[id];
        Local k;
        k.name = l.name;
        k.type = l.type;
        k.hir = id;
        k.is_mut = l.is_mut;
        k.span = l.span;
        body_.locals.push_back(k);
        const auto n = static_cast<LocalId>(body_.locals.size() - 1);
        locals_.emplace(id, n);
        return n;
    }

    LocalId temp(hir::TypeId t, Span span) {
        Local k;
        k.type = t;
        k.temp = true;
        k.span = span;
        body_.locals.push_back(k);
        return static_cast<LocalId>(body_.locals.size() - 1);
    }

    BlockId new_block() {
        body_.blocks.emplace_back();
        return static_cast<BlockId>(body_.blocks.size() - 1);
    }

    void push(Stmt s) { body_.blocks[cur_].stmts.push_back(std::move(s)); }

    void assign(Place dest, Rvalue rv, Span span) {
        Stmt s;
        s.kind = StmtKind::Assign;
        s.span = span;
        s.dest = std::move(dest);
        s.rvalue = std::move(rv);
        push(std::move(s));
    }

    void storage(StmtKind kind, LocalId l, Span span) {
        Stmt s;
        s.kind = kind;
        s.span = span;
        s.local = l;
        s.has_dest = false;
        push(std::move(s));
    }

    // Ends the current block; what follows goes into a new one, unreachable until a jump names it.
    void terminate(Terminator t) {
        body_.blocks[cur_].term = std::move(t);
        cur_ = new_block();
        spare_.push_back(cur_);
        dead_ = true;
    }
    void go(BlockId to, Span span) { terminate({TermKind::Goto, {}, to, 0, span}); }
    void enter(BlockId b) {
        cur_ = b;
        dead_ = false;
    }
    // A jump from the current block, then carry on in `b`.
    void flow_into(BlockId b, Span span) {
        go(b, span);
        enter(b);
    }

    // StorageDead, innermost first, for every scope deeper than `depth`: a way out of them.
    void exit_scopes(std::size_t depth, Span span) {
        for (std::size_t i = scopes_.size(); i > depth; --i) {
            const std::vector<LocalId>& sc = scopes_[i - 1];
            for (const LocalId l : std::views::reverse(sc)) {
                storage(StmtKind::StorageDead, l, span);
            }
        }
    }

    // ---- Operands

    static Rvalue use(Operand o) {
        Rvalue r;
        r.kind = RvalueKind::Use;
        r.ops.push_back(std::move(o));
        return r;
    }
    static Operand of(Place p) {
        Operand o;
        o.kind = OperandKind::Place;
        o.place = std::move(p);
        return o;
    }
    // `()`: what a unit expression gives (its parts have run).
    static Operand unit_value() { return Operand{}; }
    [[nodiscard]] bool is_const(DefId d) const {
        return std::any_of(m_->consts.begin(), m_->consts.end(),
                           [&](const hir::Const& c) { return c.def == d; });
    }
    static Operand constant(const hir::Expr& e, OperandKind kind = OperandKind::Const) {
        Operand o;
        o.kind = kind;
        o.constant = &e;
        return o;
    }

    // Is e a place expression (it names memory rather than computing a value)?
    [[nodiscard]] bool is_place(const hir::Expr& e) const {
        if (e.kind == ExprKind::Local || e.kind == ExprKind::Field || e.kind == ExprKind::Temp) {
            return true; // a field of a value: the value goes into a temporary first
        }
        if (e.kind == ExprKind::Index) {
            return ty(e.kids[1]->type).kind != hir::TypeKind::Range;
        }
        return e.kind == ExprKind::Unary && e.unop == ast::UnOp::Deref;
    }

    // The place an expression names, computing what it needs (an index, a base that is a value)
    // first.
    // NOLINTNEXTLINE(misc-no-recursion)
    Place place(const hir::Expr& e) {
        if (const auto it = places_.find(&e); it != places_.end()) {
            return it->second; // `p op= v` reads the place its assignment computed
        }
        if (e.kind == ExprKind::Local) {
            return Place{named(e.local), {}};
        }
        if (e.kind == ExprKind::Temp) { // drop elaboration's temporary: a local it is stored in
            const Operand v = value(*e.kids[0]);
            const LocalId t = named(e.local);
            if (!dead_) {
                assign(Place{t, {}}, use(v), e.span);
            }
            return Place{t, {}};
        }
        if (e.kind == ExprKind::Field) {
            Place p = through_refs(*e.kids[0]);
            p.projs.push_back({ProjKind::Field, static_cast<std::uint32_t>(e.value), 0, 0, e.type});
            return p;
        }
        if (e.kind == ExprKind::Index) {
            Place p = through_refs(*e.kids[0]);
            const LocalId i = into_local(*e.kids[1]);
            p.projs.push_back({ProjKind::Index, 0, 0, i, e.type});
            return p;
        }
        if (e.kind == ExprKind::Unary && e.unop == ast::UnOp::Deref) { // *p
            Place p = base(*e.kids[0]);
            p.projs.push_back({ProjKind::Deref, 0, 0, 0, e.type});
            return p;
        }
        const LocalId t = into_local(e); // a value, as a place: its temporary
        return Place{t, {}};
    }

    // The base of a projection: a place, or a value put in a temporary.
    // NOLINTNEXTLINE(misc-no-recursion)
    Place base(const hir::Expr& e) { return is_place(e) ? place(e) : Place{into_local(e), {}}; }

    // A base read through as many references as its type has (`self.len` with `self: &Ring`).
    // NOLINTNEXTLINE(misc-no-recursion)
    Place through_refs(const hir::Expr& e) {
        Place p = base(e);
        hir::TypeId t = e.type;
        while (ty(t).kind == hir::TypeKind::Ref) {
            t = ty(t).params[0];
            p.projs.push_back({ProjKind::Deref, 0, 0, 0, t});
        }
        return p;
    }

    // e's value in a local of its own (an index must be a local), unless it already is one.
    // NOLINTNEXTLINE(misc-no-recursion)
    LocalId into_local(const hir::Expr& e) {
        if (e.kind == ExprKind::Local) {
            return named(e.local);
        }
        const Operand v = value(e);
        if (v.kind == OperandKind::Place && v.place.projs.empty()) {
            return v.place.local;
        }
        const LocalId t = temp(e.type, e.span);
        assign(Place{t, {}}, use(v), e.span);
        return t;
    }

    // e as an operand, with e's span.
    // NOLINTNEXTLINE(misc-no-recursion)
    Operand value(const hir::Expr& e) {
        Operand o = computed(e);
        o.span = e.span;
        return o;
    }

    // e as an operand: a place read, a constant, or a temporary holding what it computes. A unit
    // value is a constant of nothing (its parts still run).
    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Operand computed(const hir::Expr& e) {
        if (is_place(e)) {
            return of(place(e));
        }
        const ExprKind k = e.kind;
        if (k == ExprKind::Int || k == ExprKind::Bool || k == ExprKind::Str) {
            return constant(e);
        }
        if (k == ExprKind::Item) {
            return constant(e, is_const(e.def) ? OperandKind::Const : OperandKind::Fn);
        }
        if (k == ExprKind::Builtin) {
            return constant(e, OperandKind::Fn);
        }
        if (k == ExprKind::Call) {
            return call(e);
        }
        if (k == ExprKind::If) {
            return if_expr(e);
        }
        if (k == ExprKind::Block) {
            return block(e);
        }
        if (k == ExprKind::Match) {
            return match(e);
        }
        if (k == ExprKind::Asm) {
            return asm_expr(e);
        }
        if (k == ExprKind::Binary && (e.binop == ast::BinOp::And || e.binop == ast::BinOp::Or)) {
            return junction(e);
        }
        Rvalue rv = rvalue(e);
        const LocalId t = temp(e.type, e.span);
        assign(Place{t, {}}, std::move(rv), e.span);
        return of(Place{t, {}});
    }

    // keel-trusted(7) INLINE ASSEMBLY: the asm reads its ins (and its inouts' places), then each
    // out or inout place is assigned what it computed. Every operand is a Copy scalar.
    // NOLINTNEXTLINE(misc-no-recursion)
    Operand asm_expr(const hir::Expr& e) {
        Rvalue run;
        run.kind = RvalueKind::Asm;
        run.type = e.type;
        std::vector<std::pair<Place, hir::TypeId>> outs;
        std::size_t k = 0;
        for (const hir::AsmOperand& op : e.asm_ops) {
            if (op.dir == ast::AsmDir::Clobber) {
                continue;
            }
            const hir::Expr& v = *e.kids[k++];
            if (op.dir == ast::AsmDir::In) {
                run.ops.push_back(value(v));
                continue;
            }
            Place p = place(v);
            if (op.dir == ast::AsmDir::InOut) {
                run.ops.push_back(of(p));
            }
            outs.emplace_back(std::move(p), v.type);
        }
        const LocalId t = temp(e.type, e.span);
        assign(Place{t, {}}, std::move(run), e.span);
        for (auto& [p, type] : outs) {
            Rvalue w;
            w.kind = RvalueKind::Asm;
            w.type = type;
            assign(std::move(p), std::move(w), e.span);
        }
        return of(Place{t, {}});
    }

    // An expression that computes a value without control flow.
    // NOLINTNEXTLINE(misc-no-recursion)
    Rvalue rvalue(const hir::Expr& e) {
        Rvalue r;
        r.type = e.type;
        const ExprKind k = e.kind;
        if (k == ExprKind::Unary) {
            if (e.unop == ast::UnOp::Ref || e.unop == ast::UnOp::RefMut) {
                return reference(e);
            }
            r.kind = RvalueKind::Unary;
            r.unop = e.unop;
            r.ops.push_back(value(*e.kids[0]));
        } else if (k == ExprKind::Binary) {
            r.kind = RvalueKind::Binary;
            r.binop = e.binop;
            r.ops.push_back(value(*e.kids[0]));
            r.ops.push_back(value(*e.kids[1]));
        } else if (k == ExprKind::Cast) {
            r.kind = RvalueKind::Cast;
            r.ops.push_back(value(*e.kids[0]));
        } else if (k == ExprKind::Len) {
            r.kind = RvalueKind::Len;
            r.place = through_refs(*e.kids[0]);
        } else if (k == ExprKind::Index) { // a slicing without a `&` (its type is a reference)
            return slice(e, false);
        } else if (k == ExprKind::StructLit || k == ExprKind::Variant || k == ExprKind::Array) {
            r.kind = RvalueKind::Aggregate;
            r.def = e.def;
            r.variant = static_cast<std::uint32_t>(e.value);
            for (const hir::Expr* kid : e.kids) {
                r.ops.push_back(value(*kid));
            }
        } else if (k == ExprKind::Repeat) {
            r.kind = RvalueKind::Repeat;
            r.ops.push_back(value(*e.kids[0]));
        } else if (k == ExprKind::Opaque) {
            r.kind = RvalueKind::Opaque;
        } else {
            r.kind = RvalueKind::Use; // what exec code cannot hold (spec-only): validate() says so
        }
        return r;
    }

    // `&x`, `&mut x`; `&a[i..j]` is a slicing.
    // NOLINTNEXTLINE(misc-no-recursion)
    Rvalue reference(const hir::Expr& e) {
        const hir::Expr& k = *e.kids[0];
        const bool is_mut = e.unop == ast::UnOp::RefMut;
        if (k.kind == ExprKind::Index && ty(k.kids[1]->type).kind == hir::TypeKind::Range) {
            Rvalue r = slice(k, is_mut);
            r.type = e.type;
            return r;
        }
        Rvalue r;
        r.kind = RvalueKind::Ref;
        r.type = e.type;
        r.is_mut = is_mut;
        r.place = base(k);
        return r;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Rvalue slice(const hir::Expr& e, bool is_mut) {
        Rvalue r;
        r.kind = RvalueKind::Slice;
        r.type = e.type;
        r.is_mut = is_mut;
        r.place = through_refs(*e.kids[0]);
        const hir::Expr& range = *e.kids[1];
        if (range.kind == ExprKind::Binary) {
            r.inclusive = range.binop == ast::BinOp::RangeIncl;
            r.ops.push_back(value(*range.kids[0]));
            r.ops.push_back(value(*range.kids[1]));
        }
        return r;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Operand call(const hir::Expr& e) {
        Stmt s;
        s.kind = StmtKind::Call;
        s.span = e.span;
        s.callee = value(*e.kids[0]);
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            s.args.push_back(value(*e.kids[i]));
        }
        Operand result = unit_value();
        if (unit(e.type)) {
            s.has_dest = false;
        } else {
            const LocalId t = temp(e.type, e.span);
            s.dest = Place{t, {}};
            result = of(Place{t, {}});
        }
        push(std::move(s));
        if (ty(e.type).kind == hir::TypeKind::Never) {
            terminate({TermKind::Unreachable, {}, 0, 0, e.span}); // panic(), a fn -> never
        }
        return result;
    }

    // A value made on more than one path goes into one temporary (none for unit).
    Place result_place(hir::TypeId t, Span span) {
        return unit(t) ? Place{} : Place{temp(t, span), {}};
    }
    // NOLINTNEXTLINE(misc-no-recursion)
    void into(const Place& dest, hir::TypeId t, const hir::Expr& e) {
        const Operand v = value(e);
        if (!unit(t) && !dead_) {
            assign(dest, use(v), e.span);
        }
    }
    Operand result_of(const Place& p, hir::TypeId t, const hir::Expr& e) {
        (void)e;
        return unit(t) ? unit_value() : of(p);
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Operand if_expr(const hir::Expr& e) {
        const Place dest = result_place(e.type, e.span);
        const Operand c = value(*e.kids[0]);
        const BlockId then = new_block();
        const BlockId other = new_block();
        const BlockId join = new_block();
        terminate({TermKind::Branch, c, then, other, e.span});
        enter(then);
        into(dest, e.type, *e.kids[1]);
        go(join, e.span);
        enter(other);
        if (e.kids.size() > 2) {
            into(dest, e.type, *e.kids[2]);
        }
        flow_into(join, e.span);
        return result_of(dest, e.type, e);
    }

    // a && b, a || b: b only when it decides.
    // NOLINTNEXTLINE(misc-no-recursion)
    Operand junction(const hir::Expr& e) {
        const bool is_and = e.binop == ast::BinOp::And;
        const Place dest{temp(e.type, e.span), {}};
        const Operand a = value(*e.kids[0]);
        assign(dest, use(a), e.span);
        const BlockId rhs = new_block();
        const BlockId join = new_block();
        terminate({TermKind::Branch, of(dest), is_and ? rhs : join, is_and ? join : rhs, e.span});
        enter(rhs);
        into(dest, e.type, *e.kids[1]);
        flow_into(join, e.span);
        return of(dest);
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Operand block(const hir::Expr& e) {
        scopes_.emplace_back();
        const std::size_t depth = scopes_.size() - 1;
        for (const hir::Stmt* s : e.stmts) {
            stmt(*s);
        }
        Operand v = unit_value();
        if (!e.kids.empty()) {
            v = value(*e.kids[0]);
            // the value outlives the block's locals: keep it in a temporary first
            if (v.kind == OperandKind::Place && !unit(e.type) &&
                !body_.locals[v.place.local].temp) {
                const LocalId t = temp(e.type, e.span);
                assign(Place{t, {}}, use(v), e.span);
                v = of(Place{t, {}});
            }
        }
        exit_scopes(depth, e.span);
        scopes_.pop_back();
        return v;
    }

    // match: the subject's place, then each arm in turn: test the pattern, bind, test the guard,
    // run the body. Past the last arm is unreachable (the arms are exhaustive, T0005).
    // NOLINTNEXTLINE(misc-no-recursion)
    Operand match(const hir::Expr& e) {
        const Place dest = result_place(e.type, e.span);
        const Place subject = through_refs(*e.kids[0]);
        const BlockId join = new_block();
        for (const hir::Arm& arm : e.arms) {
            const LocalId t = temp(m_->types.boolean(), arm.span);
            Rvalue test;
            test.kind = RvalueKind::Matches;
            test.type = m_->types.boolean();
            test.place = subject;
            test.pattern = arm.pattern;
            assign(Place{t, {}}, std::move(test), arm.span);
            const BlockId hit = new_block();
            const BlockId next = new_block();
            terminate({TermKind::Branch, of(Place{t, {}}), hit, next, arm.span});
            enter(hit);
            scopes_.emplace_back();
            const std::size_t depth = scopes_.size() - 1;
            bind(*arm.pattern, subject);
            if (arm.guard != nullptr) {
                const Operand g = value(*arm.guard);
                const BlockId body = new_block();
                const BlockId miss = new_block();
                terminate({TermKind::Branch, g, body, miss, arm.span});
                enter(miss); // the guard failed: leave the arm's bindings, try the next arm
                exit_scopes(depth, arm.span);
                go(next, arm.span);
                enter(body);
            }
            into(dest, e.type, *arm.body);
            exit_scopes(depth, arm.span);
            scopes_.pop_back();
            go(join, arm.span);
            enter(next);
        }
        terminate({TermKind::Unreachable, {}, 0, 0, e.span});
        enter(join);
        return result_of(dest, e.type, e);
    }

    // A pattern's bindings, each read from its part of `at` (the pattern matched: Matches).
    // NOLINTNEXTLINE(misc-no-recursion)
    void bind(const hir::Pattern& p, const Place& at) {
        switch (p.kind) {
        case hir::PatternKind::Binding: {
            const LocalId l = named(p.local);
            storage(StmtKind::StorageLive, l, p.span);
            scopes_.back().push_back(l);
            assign(Place{l, {}}, use(of(at)), p.span);
            return;
        }
        case hir::PatternKind::Variant:
            for (std::size_t i = 0; i < p.kids.size(); ++i) {
                Place sub = at;
                sub.projs.push_back({ProjKind::VariantField, static_cast<std::uint32_t>(i),
                                     static_cast<std::uint32_t>(p.index), 0, p.kids[i]->type});
                bind(*p.kids[i], sub);
            }
            return;
        case hir::PatternKind::Struct:
            for (std::size_t i = 0; i < p.kids.size(); ++i) {
                Place sub = at;
                sub.projs.push_back(
                    {ProjKind::Field, static_cast<std::uint32_t>(i), 0, 0, p.kids[i]->type});
                bind(*p.kids[i], sub);
            }
            return;
        case hir::PatternKind::Wildcard:
        case hir::PatternKind::Literal:
        case hir::PatternKind::Range:
            return;
        }
    }

    // ---- Statements

    // NOLINTNEXTLINE(misc-no-recursion)
    void stmt(const hir::Stmt& s) {
        if (s.mode != hir::Mode::Exec) {
            return; // a lemma called as a statement: proof only
        }
        switch (s.kind) {
        case hir::StmtKind::Let: {
            const hir::Local& l = (*m_)[s.local];
            if (l.mode != hir::Mode::Exec) {
                return; // a ghost let
            }
            Operand v;
            if (s.value != nullptr) {
                v = value(*s.value); // before the local's scope begins: `let x = x + 1`
            }
            const LocalId k = named(s.local);
            storage(StmtKind::StorageLive, k, s.span);
            scopes_.back().push_back(k);
            if (s.value != nullptr && !unit(l.type) && !dead_) {
                assign(Place{k, {}}, use(v), s.span);
            }
            return;
        }
        case hir::StmtKind::Assign: {
            // The place first, once; the value's left kid for `op=` is the same node.
            Place p = place(*s.place);
            places_[s.place] = p;
            const Operand v = value(*s.value);
            places_.erase(s.place);
            if (!dead_) {
                assign(std::move(p), use(v), s.span);
            }
            return;
        }
        case hir::StmtKind::Expr:
            if (s.value != nullptr) {
                (void)value(*s.value);
            }
            return;
        case hir::StmtKind::Return:
            if (s.value != nullptr) {
                const Operand v = value(*s.value);
                if (!unit(f_->ret) && !dead_) {
                    assign(Place{0, {}}, use(v), s.span);
                }
            }
            exit_scopes(0, s.span);
            terminate({TermKind::Return, {}, 0, 0, s.span});
            return;
        case hir::StmtKind::Assert:
        case hir::StmtKind::Assume:
            return; // proven, never run
        case hir::StmtKind::While:
            loop(s);
            return;
        case hir::StmtKind::Break:
        case hir::StmtKind::Continue: {
            if (loops_.empty()) {
                return; // the type checker reports it
            }
            const Loop& l = loops_.back();
            exit_scopes(l.depth, s.span);
            go(s.kind == hir::StmtKind::Break ? l.exit : l.next, s.span);
            return;
        }
        case hir::StmtKind::Opaque:
            return;
        case hir::StmtKind::Drop:
            drop(s);
            return;
        }
    }

    // A drop (KEEL-073); one with a flag runs only when the flag is true.
    // NOLINTNEXTLINE(misc-no-recursion)
    void drop(const hir::Stmt& s) {
        Place p = place(*s.place);
        if (dead_) {
            return;
        }
        Stmt d;
        d.kind = StmtKind::Drop;
        d.span = s.span;
        d.dest = std::move(p);
        if (!s.local.valid()) {
            push(std::move(d));
            return;
        }
        const BlockId run = new_block();
        const BlockId after = new_block();
        Operand flag = of(Place{named(s.local), {}});
        flag.span = s.span;
        terminate({TermKind::Branch, flag, run, after, s.span});
        enter(run);
        push(std::move(d));
        flow_into(after, s.span);
    }

    // while c { body } (a `for`, with its step): head tests c, the body runs, the step runs after
    // it and after each `continue`, then back to head.
    // NOLINTNEXTLINE(misc-no-recursion)
    void loop(const hir::Stmt& s) {
        const BlockId head = new_block();
        const BlockId body = new_block();
        const BlockId step = new_block();
        const BlockId exit = new_block();
        flow_into(head, s.span);
        const Operand c = value(*s.value);
        terminate({TermKind::Branch, c, body, exit, s.span});
        enter(body);
        loops_.push_back({step, exit, scopes_.size()});
        if (s.body != nullptr) {
            (void)value(*s.body);
        }
        loops_.pop_back();
        flow_into(step, s.span);
        if (s.step != nullptr) {
            stmt(*s.step);
        }
        go(head, s.span);
        enter(exit);
    }

    struct Loop {
        BlockId next; // continue
        BlockId exit; // break
        std::size_t depth;
    };

    const hir::Module* m_;
    const hir::Function* f_;
    Body body_;
    BlockId cur_ = 0;
    bool dead_ = false; // the current block is reached by no jump yet (after a return, ...)
    std::map<hir::LocalId, LocalId> locals_;
    std::vector<std::vector<LocalId>> scopes_; // the named locals of each enclosing block
    std::vector<Loop> loops_;
    std::map<const hir::Expr*, Place> places_; // an assignment's place, computed once
    std::vector<BlockId> spare_; // begun by terminate(): unterminated ones are unreachable
};

} // namespace

Program lower(const hir::Module& module) {
    Program p;
    for (const hir::Function& f : module.functions) {
        if (f.mode == hir::Mode::Exec) {
            p.bodies.push_back(Lowerer(module, f).run());
        }
    }
    return p;
}

namespace {

// The checks of validate(), for one body.
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class Validator {
  public:
    Validator(const Body& b, const hir::Module& m, std::string where, std::vector<std::string>& out)
        : b_(&b), m_(&m), where_(std::move(where)), out_(&out) {}

    void run() {
        if (b_->blocks.empty()) {
            problem("no blocks");
        }
        for (std::size_t i = 0; i < b_->params.size(); ++i) {
            if (b_->params[i] != i + 1) {
                problem("parameter " + std::to_string(i) + " is not _" + std::to_string(i + 1));
            }
        }
        for (std::size_t i = 0; i < b_->blocks.size(); ++i) {
            block_ = "bb" + std::to_string(i);
            const Block& bb = b_->blocks[i];
            for (const Stmt& st : bb.stmts) {
                stmt(st);
            }
            term(bb.term);
        }
        block_.clear();
        storage();
    }

  private:
    // Storage balances: the named locals live on entry to a block are the same set whichever way
    // it is reached, StorageLive never starts a live one nor StorageDead ends a dead one, and none
    // is live at a return (drop elaboration, KEEL-073, relies on this).
    void storage() {
        std::vector<std::optional<std::vector<LocalId>>> entry(b_->blocks.size());
        std::vector<BlockId> work;
        if (!b_->blocks.empty()) {
            entry[0] = std::vector<LocalId>{};
            work.push_back(0);
        }
        while (!work.empty()) {
            const BlockId id = work.back();
            work.pop_back();
            std::vector<LocalId> live = entry[id].value_or(std::vector<LocalId>{});
            block_ = "bb" + std::to_string(id);
            for (const Stmt& st : b_->blocks[id].stmts) {
                step(st, live);
            }
            const Terminator& t = b_->blocks[id].term;
            if (t.kind == TermKind::Return && !live.empty()) {
                problem("a return with _" + std::to_string(live.front()) + " still live");
            }
            std::sort(live.begin(), live.end());
            const auto flow = [&](BlockId to) {
                if (to >= b_->blocks.size()) {
                    return;
                }
                if (!entry[to]) {
                    entry[to] = live;
                    work.push_back(to);
                } else if (*entry[to] != live) {
                    problem("bb" + std::to_string(to) + " is reached with different locals live");
                }
            };
            if (t.kind == TermKind::Goto || t.kind == TermKind::Branch) {
                flow(t.target);
            }
            if (t.kind == TermKind::Branch) {
                flow(t.other);
            }
        }
    }

    // One statement's effect on the live set.
    void step(const Stmt& st, std::vector<LocalId>& live) {
        const auto at = std::find(live.begin(), live.end(), st.local);
        if (st.kind == StmtKind::StorageLive) {
            if (at != live.end()) {
                problem("_" + std::to_string(st.local) + " made live twice");
            } else {
                live.push_back(st.local);
            }
        } else if (st.kind == StmtKind::StorageDead) {
            if (at == live.end()) {
                problem("_" + std::to_string(st.local) + " ended while not live");
            } else {
                live.erase(at);
            }
        }
    }

    void problem(const std::string& what) { out_->push_back(where_ + " " + block_ + ": " + what); }

    [[nodiscard]] const hir::Type& ty(hir::TypeId t) const { return m_->types[m_->types.base(t)]; }

    void local(LocalId l) {
        if (l >= b_->locals.size()) {
            problem("_" + std::to_string(l) + " is not a local");
        }
    }

    void place(const Place& p) {
        local(p.local);
        if (p.local >= b_->locals.size()) {
            return;
        }
        hir::TypeId t = b_->locals[p.local].type;
        for (const Proj& pr : p.projs) {
            projection(pr, t);
            t = pr.type;
        }
    }

    // One step of a place, from a value of type t.
    void projection(const Proj& pr, hir::TypeId t) {
        const hir::Type& x = ty(t);
        switch (pr.kind) {
        case ProjKind::Deref:
            if (x.kind != hir::TypeKind::Ref && x.kind != hir::TypeKind::Ptr) {
                problem("a deref of a " + m_->types.name(t));
            }
            break;
        case ProjKind::Field: {
            const auto a = x.kind == hir::TypeKind::Adt ? m_->adts.find(x.def) : m_->adts.end();
            if (a == m_->adts.end() || a->second.is_enum || pr.index >= a->second.fields.size()) {
                problem("field " + std::to_string(pr.index) + " of a " + m_->types.name(t));
            }
            break;
        }
        case ProjKind::VariantField: {
            const auto a = x.kind == hir::TypeKind::Adt ? m_->adts.find(x.def) : m_->adts.end();
            if (a == m_->adts.end() || !a->second.is_enum ||
                pr.variant >= a->second.variants.size() ||
                pr.index >= a->second.variants[pr.variant].payload.size()) {
                problem("payload " + std::to_string(pr.index) + " of variant " +
                        std::to_string(pr.variant) + " of a " + m_->types.name(t));
            }
            break;
        }
        case ProjKind::Index:
            local(pr.index_local);
            if (x.kind != hir::TypeKind::Array && x.kind != hir::TypeKind::Slice &&
                x.kind != hir::TypeKind::Str) {
                problem("an index into a " + m_->types.name(t));
            }
            break;
        }
    }

    void operand(const Operand& o) {
        if (o.kind == OperandKind::Place) {
            place(o.place);
        } else if (o.kind == OperandKind::Fn && o.constant == nullptr) {
            problem("a callee with no function");
        }
    }

    void rvalue(const Rvalue& r) {
        for (const Operand& o : r.ops) {
            operand(o);
        }
        std::size_t want = 0;
        switch (r.kind) {
        case RvalueKind::Use:
        case RvalueKind::Unary:
        case RvalueKind::Cast:
        case RvalueKind::Repeat:
            want = 1;
            break;
        case RvalueKind::Binary:
        case RvalueKind::Slice:
            want = 2;
            place(r.place);
            break;
        case RvalueKind::Ref:
        case RvalueKind::Len:
            place(r.place);
            break;
        case RvalueKind::Matches:
            place(r.place);
            if (r.pattern == nullptr) {
                problem("a pattern test with no pattern");
            }
            break;
        case RvalueKind::Aggregate:
        case RvalueKind::Opaque:
        case RvalueKind::Asm:
            return; // any number
        }
        if (r.kind == RvalueKind::Binary) {
            // a Binary has no place: the check above was for Slice
        }
        if (r.ops.size() != want) {
            problem("an rvalue with " + std::to_string(r.ops.size()) + " operands, not " +
                    std::to_string(want) + " (a construct exec code cannot hold?)");
        }
    }

    void stmt(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::Assign:
            place(s.dest);
            rvalue(s.rvalue);
            return;
        case StmtKind::Drop:
            place(s.dest);
            return;
        case StmtKind::Call:
            if (s.has_dest) {
                place(s.dest);
            }
            operand(s.callee);
            for (const Operand& a : s.args) {
                operand(a);
            }
            return;
        case StmtKind::StorageLive:
        case StmtKind::StorageDead:
            local(s.local);
            if (s.local == 0 || s.local <= b_->params.size() ||
                (s.local < b_->locals.size() && b_->locals[s.local].temp)) {
                problem("storage of _" + std::to_string(s.local) +
                        ", which is not a named local of the body");
            }
            return;
        }
    }

    void term(const Terminator& t) {
        const auto block = [&](BlockId id) {
            if (id >= b_->blocks.size()) {
                problem("a jump to bb" + std::to_string(id) + ", which does not exist");
            }
        };
        switch (t.kind) {
        case TermKind::None:
            problem("not terminated");
            return;
        case TermKind::Goto:
            block(t.target);
            return;
        case TermKind::Branch:
            operand(t.cond);
            block(t.target);
            block(t.other);
            return;
        case TermKind::Return:
        case TermKind::Unreachable:
            return;
        }
    }

    const Body* b_;
    const hir::Module* m_;
    std::string where_;
    std::vector<std::string>* out_;
    std::string block_;
};

} // namespace

std::vector<std::string> validate(const Program& program, const hir::Module& module) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < program.bodies.size(); ++i) {
        Validator(program.bodies[i], module, "body " + std::to_string(i), out).run();
    }
    return out;
}

namespace {

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class Dumper {
  public:
    Dumper(const hir::Module& m, const Interner& names) : m_(&m), names_(&names) {}

    std::string body(const Body& b) {
        b_ = &b;
        std::string o = "fn " + title(*b.fn) + "(";
        for (std::size_t i = 0; i < b.params.size(); ++i) {
            o += (i == 0 ? "_" : ", _") + std::to_string(b.params[i]);
        }
        o += ") -> " + m_->types.name(b.locals[0].type) + " {\n";
        for (std::size_t i = 0; i < b.locals.size(); ++i) {
            const Local& l = b.locals[i];
            o += "    let " + std::string(l.is_mut ? "mut " : "") + "_" + std::to_string(i) + ": " +
                 m_->types.name(l.type);
            if (i == 0) {
                o += " // return";
            } else if (i <= b.params.size()) {
                o += " // param " + name(l);
            } else if (l.name.valid()) {
                o += " // " + name(l);
            }
            o += "\n";
        }
        for (std::size_t i = 0; i < b.blocks.size(); ++i) {
            o += "    bb" + std::to_string(i) + ": {\n";
            for (const Stmt& s : b.blocks[i].stmts) {
                o += "        " + stmt(s) + "\n";
            }
            o += "        " + term(b.blocks[i].term) + "\n    }\n";
        }
        return o + "}\n";
    }

  private:
    std::string title(const hir::Function& f) {
        if (f.is_test()) {
            return "test " + std::string(names_->str(f.test_name));
        }
        std::string t = f.name.valid() ? std::string(names_->str(f.name)) : "?";
        if (f.module < m_->modules.size() && !m_->modules[f.module].empty()) {
            t = m_->modules[f.module] + "." + t;
        }
        return t + f.instance;
    }
    [[nodiscard]] std::string name(const Local& l) const {
        return l.name.valid() ? std::string(names_->str(l.name)) : "";
    }

    static std::string place(const Place& p) {
        std::string o = "_" + std::to_string(p.local);
        for (const Proj& pr : p.projs) {
            switch (pr.kind) {
            case ProjKind::Deref:
                o.insert(0, "(*");
                o += ")";
                break;
            case ProjKind::Field:
                o += "." + std::to_string(pr.index);
                break;
            case ProjKind::VariantField:
                o += " as #" + std::to_string(pr.variant) + "." + std::to_string(pr.index);
                o.insert(0, "(");
                o += ")";
                break;
            case ProjKind::Index:
                o += "[_" + std::to_string(pr.index_local) + "]";
                break;
            }
        }
        return o;
    }

    std::string constant(const hir::Expr& e) {
        if (e.kind == ExprKind::Int) {
            return std::string(e.negative ? "-" : "") + std::to_string(e.value) + "_" +
                   m_->types.name(e.type);
        }
        if (e.kind == ExprKind::Bool) {
            return e.value != 0 ? "true" : "false";
        }
        if (e.kind == ExprKind::Str || e.kind == ExprKind::Item || e.kind == ExprKind::Builtin) {
            return e.text.valid() ? std::string(names_->str(e.text)) : "item";
        }
        return "?";
    }

    std::string operand(const Operand& o) {
        switch (o.kind) {
        case OperandKind::Place:
            return place(o.place);
        case OperandKind::Const:
            return o.constant == nullptr ? "()" : constant(*o.constant);
        case OperandKind::Fn:
            return o.constant == nullptr ? "?" : constant(*o.constant);
        }
        return "?";
    }

    std::string ops(const std::vector<Operand>& v) {
        std::string o;
        for (const Operand& x : v) {
            o += (o.empty() ? "" : ", ") + operand(x);
        }
        return o;
    }

    std::string rvalue(const Rvalue& r) {
        switch (r.kind) {
        case RvalueKind::Use:
            return r.ops.empty() ? "?" : operand(r.ops[0]);
        case RvalueKind::Unary:
            return std::string(ast::spelling(r.unop)) + " " + operand(r.ops[0]);
        case RvalueKind::Binary:
            return operand(r.ops[0]) + " " + std::string(ast::spelling(r.binop)) + " " +
                   operand(r.ops[1]);
        case RvalueKind::Cast:
            return operand(r.ops[0]) + " as " + m_->types.name(r.type);
        case RvalueKind::Ref:
            return std::string(r.is_mut ? "&mut " : "&") + place(r.place);
        case RvalueKind::Slice:
            return std::string(r.is_mut ? "&mut " : "&") + place(r.place) + "[" +
                   (r.ops.size() == 2
                        ? operand(r.ops[0]) + (r.inclusive ? "..=" : "..") + operand(r.ops[1])
                        : "?") +
                   "]";
        case RvalueKind::Len:
            return place(r.place) + ".len";
        case RvalueKind::Aggregate:
            return m_->types.name(r.type) +
                   (r.def.valid() && ty(r.type).kind == hir::TypeKind::Adt &&
                            m_->adts.contains(ty(r.type).def) && m_->adts.at(ty(r.type).def).is_enum
                        ? "#" + std::to_string(r.variant)
                        : "") +
                   " {" + ops(r.ops) + "}";
        case RvalueKind::Repeat:
            return "[" + operand(r.ops[0]) + "; " + std::to_string(ty(r.type).len) + "]";
        case RvalueKind::Matches:
            return "matches(" + place(r.place) + ", " +
                   (r.pattern == nullptr ? std::string("?") : pattern(*r.pattern)) + ")";
        case RvalueKind::Opaque:
            return "opaque";
        case RvalueKind::Asm:
            return "asm(" + ops(r.ops) + ")";
        }
        return "?";
    }

    [[nodiscard]] const hir::Type& ty(hir::TypeId t) const { return m_->types[m_->types.base(t)]; }

    // A pattern as written, variants by number: `#0(_)`, `{1, _}`, `3..=5`.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string pattern(const hir::Pattern& p) {
        const auto number = [](std::uint64_t v, bool neg) {
            return std::string(neg ? "-" : "") + std::to_string(v);
        };
        std::string kids;
        for (const hir::Pattern* k : p.kids) {
            kids += (kids.empty() ? "" : ", ") + pattern(*k);
        }
        switch (p.kind) {
        case hir::PatternKind::Wildcard:
            return "_";
        case hir::PatternKind::Binding: // `?`'s bindings have no name (KEEL-027)
            return (*m_)[p.local].name.valid() ? std::string(names_->str((*m_)[p.local].name))
                                               : "%" + std::to_string(p.local.raw());
        case hir::PatternKind::Literal:
            if (ty(p.type).kind == hir::TypeKind::Bool) {
                return p.value != 0 ? "true" : "false";
            }
            return number(p.value, p.negative);
        case hir::PatternKind::Range:
            return number(p.value, p.negative) + (p.inclusive ? "..=" : "..") +
                   number(p.hi, p.hi_negative);
        case hir::PatternKind::Variant:
            return "#" + std::to_string(p.index) + (kids.empty() ? "" : "(" + kids + ")");
        case hir::PatternKind::Struct:
            return "{" + kids + "}";
        }
        return "?";
    }

    std::string stmt(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::Assign:
            return place(s.dest) + " = " + rvalue(s.rvalue);
        case StmtKind::Call:
            return (s.has_dest ? place(s.dest) + " = " : std::string()) + "call " +
                   operand(s.callee) + "(" + ops(s.args) + ")";
        case StmtKind::StorageLive:
            return "live _" + std::to_string(s.local);
        case StmtKind::StorageDead:
            return "dead _" + std::to_string(s.local);
        case StmtKind::Drop:
            return "drop " + place(s.dest);
        }
        return "?";
    }

    std::string term(const Terminator& t) {
        switch (t.kind) {
        case TermKind::None:
            return "<not terminated>";
        case TermKind::Goto:
            return "goto bb" + std::to_string(t.target);
        case TermKind::Branch:
            return "if " + operand(t.cond) + " goto bb" + std::to_string(t.target) + " else bb" +
                   std::to_string(t.other);
        case TermKind::Return:
            return "return";
        case TermKind::Unreachable:
            return "unreachable";
        }
        return "?";
    }

    const hir::Module* m_;
    const Interner* names_;
    const Body* b_ = nullptr;
};

} // namespace

std::string dump(const Program& program, const hir::Module& module, const Interner& names) {
    Dumper d(module, names);
    std::string o;
    for (const Body& b : program.bodies) {
        o += (o.empty() ? "" : "\n") + d.body(b);
    }
    return o;
}

} // namespace keel::own
