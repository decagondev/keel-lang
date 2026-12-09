// The mode pass (KEEL-022): keel-contracts(7) MODES. An expression's mode is the highest of its
// context's, its own (a ghost variable, a spec fn, `forall`, ...) and its children's. In exec
// context, the innermost expression whose own mode is not exec is reported once (T0010), and then
// counts as exec, so its parents report nothing more. Spec-only types in compiled positions are
// T0012.
#include "modes.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace keel::types {

namespace {

using ast::as;
using ast::ExprKind;
using resolve::DefKind;

Mode higher(Mode a, Mode b) {
    return static_cast<Mode>(std::max(static_cast<int>(a), static_cast<int>(b)));
}

// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
class ModeChecker {
  public:
    ModeChecker(const resolve::Resolution& r, const Interner& names, Typing& out, DiagSink& diags)
        : r_(&r), names_(&names), out_(&out), diags_(&diags) {}

    void module(const ast::Module& m) {
        for (const ast::Item* it : m.items) {
            if (!ast::has_errors(*it, *names_)) {
                item(*it);
            }
        }
    }

  private:
    // ---- Items: each part's context

    void item(const ast::Item& it) {
        switch (it.kind) {
        case ast::ItemKind::Fn:
            fn(as<ast::FnItem>(it));
            return;
        case ast::ItemKind::Const: {
            const auto& c = as<ast::ConstItem>(it);
            if (c.type != nullptr) {
                type(*c.type, Mode::Exec);
            }
            (void)expr(*c.value, Mode::Exec);
            return;
        }
        case ast::ItemKind::Law: {
            const auto& l = as<ast::LawItem>(it);
            params(l.params, Mode::Spec);
            (void)expr(*l.rule, Mode::Spec);
            if (l.proof != nullptr) {
                (void)expr(*l.proof, Mode::Ghost);
            }
            return;
        }
        case ast::ItemKind::Struct: {
            const auto& st = as<ast::StructItem>(it);
            for (const ast::Field& f : st.fields) {
                type(*f.type, Mode::Exec); // fields hold run-time data
            }
            if (st.invariant != nullptr) {
                (void)expr(*st.invariant, Mode::Spec);
            }
            return;
        }
        case ast::ItemKind::Alias: {
            const auto& al = as<ast::AliasItem>(it);
            if (al.where != nullptr) {
                (void)expr(*al.where, Mode::Spec);
            }
            return;
        }
        case ast::ItemKind::Trait:
            for (const ast::Item* member : as<ast::TraitItem>(it).items) {
                item(*member);
            }
            return;
        case ast::ItemKind::Impl:
            for (const ast::Item* member : as<ast::ImplItem>(it).items) {
                item(*member);
            }
            return;
        case ast::ItemKind::Test:
            (void)expr(*as<ast::TestItem>(it).body, Mode::Exec);
            return;
        case ast::ItemKind::Enum:
        case ast::ItemKind::Use:
        case ast::ItemKind::Error:
            return;
        }
    }

    void fn(const ast::FnItem& f) {
        // exec fn: signature and body compiled; spec fn: all spec; lemma: ghost body
        Mode sig = Mode::Exec;
        Mode body = Mode::Exec;
        if (f.is_spec) {
            sig = body = Mode::Spec;
        } else if (f.is_lemma) {
            sig = Mode::Spec;
            body = Mode::Ghost;
        }
        params(f.params, sig);
        if (f.ret != nullptr) {
            type(*f.ret, sig);
        }
        for (const ast::Contract& c : f.contracts) {
            (void)expr(*c.expr, Mode::Spec);
        }
        if (f.body != nullptr) { // a trait's method is a signature (KEEL-028)
            (void)expr(*f.body, body);
        }
    }

    void params(std::span<const ast::Param> ps, Mode m) {
        for (const ast::Param& p : ps) {
            if (p.type != nullptr) {
                type(*p.type, m);
            }
            declare(&p, m);
        }
    }

    // ---- T0012: spec-only types where something is compiled

    void type(const ast::Type& t, Mode ctx) {
        switch (t.kind) {
        case ast::TypeKind::Named: {
            const auto& n = as<ast::NamedType>(t);
            const resolve::Use* use = r_->use_of(&t);
            if (ctx == Mode::Exec && use != nullptr && use->def.valid() &&
                r_->defs[use->def].kind == DefKind::BuiltinType) {
                const std::string_view name = names_->str(r_->defs[use->def].name);
                if (name == "int" || name == "nat" || name == "seq" || name == "set" ||
                    name == "map") {
                    Diagnostic d(Code::T0012, t.span,
                                 "`" + std::string(name) +
                                     "` is a spec-only type: compiled code cannot hold it");
                    d.with_help(
                        name == "int" || name == "nat"
                            ? "use a machine type such as `u64`, or move this into a contract"
                            : "use an array or slice, or move this into a contract");
                    diags_->report(std::move(d));
                }
            }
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
            (void)expr(*a.len, ctx);
            return;
        }
        case ast::TypeKind::Slice:
            type(*as<ast::SliceType>(t).elem, ctx);
            return;
        case ast::TypeKind::Never:
        case ast::TypeKind::Unit:
        case ast::TypeKind::Error:
        case ast::TypeKind::ConstArg:
            return;
        }
    }

    // ---- Definitions' modes

    void declare(const void* decl, Mode m) {
        const resolve::DefId id = r_->decl_of(decl);
        if (id.valid()) {
            def_modes_[id] = m;
        }
    }

    [[nodiscard]] Mode def_mode(resolve::DefId id) const {
        if (const auto it = def_modes_.find(id); it != def_modes_.end()) {
            return it->second;
        }
        switch (r_->defs[id].kind) {
        case DefKind::SpecFn:
        case DefKind::Law:
        case DefKind::Field: // a bare field: only inside its struct's invariant
            return Mode::Spec;
        case DefKind::Lemma:
            return Mode::Ghost;
        case DefKind::Fn:
        case DefKind::Struct:
        case DefKind::Enum:
        case DefKind::Variant:
        case DefKind::Alias:
        case DefKind::Trait:
        case DefKind::Const:
        case DefKind::Test:
        case DefKind::Import:
        case DefKind::Param:
        case DefKind::SelfParam:
        case DefKind::Local:
        case DefKind::BuiltinType:
        case DefKind::BuiltinFn:
        case DefKind::TypeParam:
        case DefKind::ConstParam: // a number, in every mode (KEEL-125)
        case DefKind::SelfType:
            break;
        }
        return Mode::Exec;
    }

    // The mode an expression has by itself, and why, if it is not exec.
    Mode intrinsic(const ast::Expr& e, std::string& why) const {
        if (e.kind == ExprKind::Name) {
            const resolve::Use* use = r_->use_of(&e);
            if (use == nullptr || !use->def.valid()) {
                return Mode::Exec;
            }
            const resolve::Def& d = r_->defs[use->def];
            const Mode m = def_mode(use->def);
            const std::string name(names_->str(d.name));
            if (d.kind == DefKind::Local || d.kind == DefKind::Param) {
                why = "`" + name + "` is a " + std::string(mode_name(m)) +
                      " variable: compiled code cannot read it";
            } else if (d.kind == DefKind::Lemma) {
                why =
                    "`" + name + "` is a lemma: call it as a statement of its own, not for a value";
            } else {
                why = "`" + name + "` is a " + std::string(resolve::kind_name(d.kind)) +
                      ": compiled code cannot use it";
            }
            return m;
        }
        if (e.kind == ExprKind::Quant) {
            why = std::string("`") + (as<ast::QuantExpr>(e).is_forall ? "forall" : "exists") +
                  "` is spec-only";
            return Mode::Spec;
        }
        if (const auto op = out_->spec_ops.find(&e);
            op != out_->spec_ops.end() &&
            (op->second == hir::SpecOp::SeqOf || op->second == hir::SpecOp::SeqEmpty ||
             op->second == hir::SpecOp::SetEmpty || op->second == hir::SpecOp::MapEmpty)) {
            why = "`" + std::string(hir::spec_op_name(op->second)) +
                  "` is spec-only: it makes a mathematical value (std.spec(3))";
            return Mode::Spec; // the other operations act on a value that is spec already
        }
        if (e.kind == ExprKind::Old || e.kind == ExprKind::Result) {
            why = e.kind == ExprKind::Old ? "`old` is spec-only" : "`result` is spec-only";
            return Mode::Spec;
        }
        if (e.kind == ExprKind::Binary) {
            const ast::BinOp op = as<ast::BinaryExpr>(e).op;
            if (op == ast::BinOp::Implies || op == ast::BinOp::Iff) {
                why = "`" + std::string(ast::spelling(op)) + "` is spec-only";
                return Mode::Spec;
            }
        }
        return Mode::Exec;
    }

    // ---- Expressions

    Mode expr(const ast::Expr& e, Mode ctx) {
        if (e.kind == ExprKind::Asm && ctx != Mode::Exec) { // keel-trusted(7) INLINE ASSEMBLY
            Diagnostic d(Code::T0001, e.span, "an asm runs instructions: a contract cannot");
            d.with_help("run it as a statement of the trusted code, and state what it did with "
                        "`assume`");
            diags_->report(std::move(d));
        }
        Mode m = higher(ctx, children(e, ctx));
        std::string why;
        const Mode own = intrinsic(e, why);
        if (ctx == Mode::Exec && own != Mode::Exec) {
            Diagnostic d(Code::T0010, e.span, why);
            d.with_help("use it in a contract, a law or ghost code");
            diags_->report(std::move(d));
            out_->modes[&e] = own; // recorded as it is; the parent counts it as reported
            return Mode::Exec;
        }
        m = higher(m, own);
        out_->modes[&e] = m;
        return m;
    }

    // The highest mode among e's children (exec if none), each visited in context `ctx`.
    Mode children(const ast::Expr& e, Mode ctx) {
        Mode m = Mode::Exec;
        const auto sub = [&](const ast::Expr* x) {
            if (x != nullptr) {
                m = higher(m, expr(*x, ctx));
            }
        };
        switch (e.kind) {
        case ExprKind::Paren:
            sub(as<ast::ParenExpr>(e).inner);
            break;
        case ExprKind::Block:
            m = block(as<ast::BlockExpr>(e), ctx);
            break;
        case ExprKind::If: {
            const auto& i = as<ast::IfExpr>(e);
            sub(i.cond);
            sub(i.then);
            sub(i.otherwise);
            break;
        }
        case ExprKind::Unary:
            sub(as<ast::UnaryExpr>(e).operand);
            break;
        case ExprKind::Cast:
            sub(as<ast::CastExpr>(e).value);
            type(*as<ast::CastExpr>(e).type, ctx);
            break;
        case ExprKind::Binary:
            sub(as<ast::BinaryExpr>(e).lhs);
            sub(as<ast::BinaryExpr>(e).rhs);
            break;
        case ExprKind::Chain:
            for (const ast::Expr* x : as<ast::ChainExpr>(e).operands) {
                sub(x);
            }
            break;
        case ExprKind::Call:
            sub(as<ast::CallExpr>(e).callee);
            for (const ast::Expr* x : as<ast::CallExpr>(e).args) {
                sub(x);
            }
            break;
        case ExprKind::Field:
            sub(as<ast::FieldExpr>(e).base);
            break;
        case ExprKind::Index:
            sub(as<ast::IndexExpr>(e).base);
            sub(as<ast::IndexExpr>(e).index);
            break;
        case ExprKind::Try:
            sub(as<ast::TryExpr>(e).inner);
            break;
        case ExprKind::Array:
            for (const ast::Expr* x : as<ast::ArrayExpr>(e).elems) {
                sub(x);
            }
            break;
        case ExprKind::Repeat:
            sub(as<ast::RepeatExpr>(e).value);
            sub(as<ast::RepeatExpr>(e).count);
            break;
        case ExprKind::Old:
            (void)expr(*as<ast::OldExpr>(e).inner, Mode::Spec);
            break;
        case ExprKind::Quant:
            quantifier(as<ast::QuantExpr>(e));
            break;
        case ExprKind::Asm:
            for (const ast::AsmOperand& op : as<ast::AsmExpr>(e).operands) {
                sub(op.value);
            }
            break;
        case ExprKind::StructLit:
            for (const ast::FieldInit& f : as<ast::StructLitExpr>(e).fields) {
                sub(f.value);
            }
            break;
        case ExprKind::Match: {
            const auto& mt = as<ast::MatchExpr>(e);
            sub(mt.subject);
            for (const ast::Arm& a : mt.arms) {
                sub(a.guard);
                sub(a.body);
            }
            break;
        }
        case ExprKind::Int:
        case ExprKind::Str:
        case ExprKind::Byte:
        case ExprKind::Bool:
        case ExprKind::Name:
        case ExprKind::Result:
        case ExprKind::SelfValue:
        case ExprKind::Error:
            break;
        }
        return m;
    }

    // A quantifier is spec throughout, whatever its context: only its own use is the offence.
    void quantifier(const ast::QuantExpr& q) {
        if (q.range != nullptr) {
            (void)expr(*q.range, Mode::Spec);
            declare(&q, Mode::Spec);
        }
        for (const ast::Param& p : q.typed) {
            declare(&p, Mode::Spec);
        }
        if (q.trigger != nullptr) {
            (void)expr(*q.trigger, Mode::Spec);
        }
        (void)expr(*q.body, Mode::Spec);
    }

    Mode block(const ast::BlockExpr& b, Mode ctx) {
        Mode m = Mode::Exec;
        for (const ast::Stmt* s : b.stmts) {
            m = higher(m, stmt(*s, ctx));
        }
        if (b.tail != nullptr && lemma_call(*b.tail)) {
            (void)expr(*b.tail, higher(ctx, Mode::Ghost)); // `{ ...; lemma(x) }`: a statement
        } else if (b.tail != nullptr) {
            m = higher(m, expr(*b.tail, ctx));
        }
        return m;
    }

    // ---- Statements: ghost and spec ones are their own context; they add nothing to the block.

    Mode stmt(const ast::Stmt& s, Mode ctx) {
        switch (s.kind) {
        case ast::StmtKind::Let: {
            const auto& l = as<ast::LetStmt>(s);
            const Mode m = l.is_ghost ? higher(ctx, Mode::Ghost) : ctx;
            if (l.type != nullptr) {
                type(*l.type, m);
            }
            (void)expr(*l.init, m);
            declare(&s, m);
            return Mode::Exec;
        }
        case ast::StmtKind::Var: {
            const auto& v = as<ast::VarStmt>(s);
            if (v.type != nullptr) {
                type(*v.type, ctx);
            }
            (void)expr(*v.init, ctx);
            declare(&s, ctx);
            return Mode::Exec;
        }
        case ast::StmtKind::Assign:
            (void)expr(*as<ast::AssignStmt>(s).place, ctx);
            (void)expr(*as<ast::AssignStmt>(s).value, ctx);
            return Mode::Exec;
        case ast::StmtKind::Expr: {
            const ast::Expr& x = *as<ast::ExprStmt>(s).expr;
            (void)expr(x, lemma_call(x) ? higher(ctx, Mode::Ghost) : ctx); // a lemma call is ghost
            return Mode::Exec;
        }
        case ast::StmtKind::Return:
            if (const ast::Expr* v = as<ast::ReturnStmt>(s).value) {
                (void)expr(*v, ctx);
            }
            return Mode::Exec;
        case ast::StmtKind::Assert:
            (void)expr(*as<ast::AssertStmt>(s).cond, Mode::Spec);
            return Mode::Exec;
        case ast::StmtKind::Assume:
            (void)expr(*as<ast::AssumeStmt>(s).cond, Mode::Spec);
            return Mode::Exec;
        case ast::StmtKind::Trusted:
            (void)expr(*as<ast::TrustedStmt>(s).body, ctx);
            return Mode::Exec;
        case ast::StmtKind::While: {
            const auto& w = as<ast::WhileStmt>(s);
            (void)expr(*w.cond, ctx);
            clauses(w.clauses);
            (void)expr(*w.body, ctx);
            return Mode::Exec;
        }
        case ast::StmtKind::For: {
            const auto& f = as<ast::ForStmt>(s);
            (void)expr(*f.range, ctx);
            declare(&s, ctx);
            clauses(f.clauses);
            (void)expr(*f.body, ctx);
            return Mode::Exec;
        }
        case ast::StmtKind::Reveal:
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::Error:
            return Mode::Exec;
        }
        return Mode::Exec;
    }

    void clauses(std::span<const ast::LoopClause> cs) {
        for (const ast::LoopClause& c : cs) {
            (void)expr(*c.expr, Mode::Spec);
        }
    }

    [[nodiscard]] bool lemma_call(const ast::Expr& e) const {
        if (e.kind != ExprKind::Call) {
            return false;
        }
        const resolve::Use* use = r_->use_of(as<ast::CallExpr>(e).callee);
        return use != nullptr && use->def.valid() && r_->defs[use->def].kind == DefKind::Lemma;
    }

    const resolve::Resolution* r_;
    const Interner* names_;
    Typing* out_;
    DiagSink* diags_;
    std::unordered_map<resolve::DefId, Mode> def_modes_;
};
// NOLINTEND(misc-no-recursion)

// The validator (TY-001): a walk of its own over expressions and exec statements.
// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
class Validator {
  public:
    explicit Validator(const Typing& t) : t_(&t) {}
    [[nodiscard]] std::vector<const ast::Expr*> take() { return std::move(out_); }

    void item(const ast::Item& it) {
        if (it.kind == ast::ItemKind::Fn) {
            root(as<ast::FnItem>(it).body);
        } else if (it.kind == ast::ItemKind::Const) {
            root(as<ast::ConstItem>(it).value);
        } else if (it.kind == ast::ItemKind::Test) {
            root(as<ast::TestItem>(it).body);
        } else if (it.kind == ast::ItemKind::Impl) {
            for (const ast::Item* m : as<ast::ImplItem>(it).items) {
                item(*m);
            }
        }
    }

  private:
    [[nodiscard]] Mode mode(const ast::Expr* e) const {
        const auto it = t_->modes.find(e);
        return it == t_->modes.end() ? Mode::Exec : it->second;
    }
    void root(const ast::Expr* e) {
        if (e != nullptr) {
            visit(*e);
        }
    }
    void edge(const ast::Expr& parent, const ast::Expr* child) {
        if (child == nullptr) {
            return;
        }
        if (mode(&parent) == Mode::Exec && mode(child) != Mode::Exec) {
            out_.push_back(child);
        }
        visit(*child);
    }
    void visit(const ast::Expr& e) {
        switch (e.kind) {
        case ExprKind::Paren:
            edge(e, as<ast::ParenExpr>(e).inner);
            return;
        case ExprKind::Block: {
            const auto& b = as<ast::BlockExpr>(e);
            for (const ast::Stmt* s : b.stmts) {
                statement(e, *s);
            }
            edge(e, b.tail);
            return;
        }
        case ExprKind::If:
            edge(e, as<ast::IfExpr>(e).cond);
            edge(e, as<ast::IfExpr>(e).then);
            edge(e, as<ast::IfExpr>(e).otherwise);
            return;
        case ExprKind::Unary:
            edge(e, as<ast::UnaryExpr>(e).operand);
            return;
        case ExprKind::Cast:
            edge(e, as<ast::CastExpr>(e).value);
            return;
        case ExprKind::Binary:
            edge(e, as<ast::BinaryExpr>(e).lhs);
            edge(e, as<ast::BinaryExpr>(e).rhs);
            return;
        case ExprKind::Chain:
            for (const ast::Expr* x : as<ast::ChainExpr>(e).operands) {
                edge(e, x);
            }
            return;
        case ExprKind::Call:
            edge(e, as<ast::CallExpr>(e).callee);
            for (const ast::Expr* x : as<ast::CallExpr>(e).args) {
                edge(e, x);
            }
            return;
        case ExprKind::Field:
            edge(e, as<ast::FieldExpr>(e).base);
            return;
        case ExprKind::Index:
            edge(e, as<ast::IndexExpr>(e).base);
            edge(e, as<ast::IndexExpr>(e).index);
            return;
        case ExprKind::Try:
            edge(e, as<ast::TryExpr>(e).inner);
            return;
        case ExprKind::Array:
            for (const ast::Expr* x : as<ast::ArrayExpr>(e).elems) {
                edge(e, x);
            }
            return;
        case ExprKind::Repeat:
            edge(e, as<ast::RepeatExpr>(e).value);
            edge(e, as<ast::RepeatExpr>(e).count);
            return;
        case ExprKind::StructLit:
            for (const ast::FieldInit& f : as<ast::StructLitExpr>(e).fields) {
                edge(e, f.value);
            }
            return;
        case ExprKind::Match:
            edge(e, as<ast::MatchExpr>(e).subject);
            for (const ast::Arm& a : as<ast::MatchExpr>(e).arms) {
                edge(e, a.guard);
                edge(e, a.body);
            }
            return;
        case ExprKind::Asm:
            for (const ast::AsmOperand& op : as<ast::AsmExpr>(e).operands) {
                edge(e, op.value);
            }
            return;
        case ExprKind::Old:
        case ExprKind::Quant:
        case ExprKind::Int:
        case ExprKind::Str:
        case ExprKind::Byte:
        case ExprKind::Bool:
        case ExprKind::Name:
        case ExprKind::Result:
        case ExprKind::SelfValue:
        case ExprKind::Error:
            return; // spec inside: never compiled, so nothing to check below
        }
    }
    // An exec statement's expressions are the block's children; ghost and spec statements
    // (ghost let, assert, loop clauses, a lemma call) are not compiled, so they are skipped.
    void statement(const ast::Expr& block, const ast::Stmt& s) {
        switch (s.kind) {
        case ast::StmtKind::Let:
            if (!as<ast::LetStmt>(s).is_ghost) {
                edge(block, as<ast::LetStmt>(s).init);
            }
            return;
        case ast::StmtKind::Var:
            edge(block, as<ast::VarStmt>(s).init);
            return;
        case ast::StmtKind::Assign:
            edge(block, as<ast::AssignStmt>(s).place);
            edge(block, as<ast::AssignStmt>(s).value);
            return;
        case ast::StmtKind::Expr: {
            const ast::Expr* x = as<ast::ExprStmt>(s).expr;
            if (x->kind != ExprKind::Call || mode(x) != Mode::Ghost) { // a lemma call is ghost
                edge(block, x);
            }
            return;
        }
        case ast::StmtKind::Return:
            edge(block, as<ast::ReturnStmt>(s).value);
            return;
        case ast::StmtKind::While:
            edge(block, as<ast::WhileStmt>(s).cond);
            edge(block, as<ast::WhileStmt>(s).body);
            return;
        case ast::StmtKind::For:
            edge(block, as<ast::ForStmt>(s).range);
            edge(block, as<ast::ForStmt>(s).body);
            return;
        case ast::StmtKind::Trusted:
            edge(block, as<ast::TrustedStmt>(s).body);
            return;
        case ast::StmtKind::Assert:
        case ast::StmtKind::Assume:
        case ast::StmtKind::Reveal:
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::Error:
            return;
        }
    }

    const Typing* t_;
    std::vector<const ast::Expr*> out_;
};
// NOLINTEND(misc-no-recursion)

} // namespace

std::vector<const ast::Expr*> mode_violations(const ast::Module& module, const Typing& typing) {
    Validator v(typing);
    for (const ast::Item* it : module.items) {
        v.item(*it);
    }
    return v.take();
}

void check_modes(const ast::Module& module, const resolve::Resolution& resolution,
                 const Interner& names, Typing& typing, DiagSink& diags) {
    ModeChecker(resolution, names, typing, diags).module(module);
}

} // namespace keel::types
