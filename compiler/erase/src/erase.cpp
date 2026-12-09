// Includes its own public header first, which proves the header is self-contained.
#include "keel/erase.h"

#include <algorithm>
#include <map>
#include <utility>

namespace keel::erase {

namespace {

// Copies the exec parts of one module's nodes into another.
class Eraser {
  public:
    Eraser(const hir::Module& from, hir::Module& to, Options options)
        : from_(&from), to_(&to), options_(options) {}

    // NOLINTNEXTLINE(misc-no-recursion): expressions are trees
    const hir::Expr* expr(const hir::Expr* e) {
        if (e == nullptr) {
            return nullptr;
        }
        if (const auto it = done_.find(e); it != done_.end()) {
            return it->second; // a shared node (`a[i] += 1` reads its place) stays shared
        }
        hir::Expr& c = to_->exprs.emplace_back(*e);
        done_.emplace(e, &c);
        c.kids.clear();
        c.stmts.clear();
        for (const hir::Expr* k : e->kids) {
            c.kids.push_back(expr(k));
        }
        for (const hir::Stmt* s : e->stmts) {
            if (const hir::Stmt* kept = stmt(s)) {
                c.stmts.push_back(kept);
            }
        }
        c.range = expr(e->range); // a quantifier's: copied too, so no pointer into `from`
        c.trigger = expr(e->trigger);
        for (hir::Arm& arm : c.arms) { // a match's (KEEL-026)
            arm.pattern = pattern(arm.pattern);
            arm.guard = expr(arm.guard);
            arm.body = expr(arm.body);
        }
        return &c;
    }

    // NOLINTNEXTLINE(misc-no-recursion): patterns are trees
    const hir::Pattern* pattern(const hir::Pattern* p) {
        if (p == nullptr) {
            return nullptr;
        }
        hir::Pattern& c = to_->patterns.emplace_back(*p);
        for (const hir::Pattern*& k : c.kids) {
            k = pattern(k);
        }
        return &c;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    const hir::Stmt* stmt(const hir::Stmt* s) {
        if (s == nullptr || ghost(*s)) {
            return nullptr;
        }
        hir::Stmt& c = to_->stmts.emplace_back(*s);
        if (s->kind == hir::StmtKind::Assert) { // kept: --paranoid checks it at run time
            c.mode = hir::Mode::Exec;
            c.value = exec_copy(s->value);
            return &c;
        }
        c.place = expr(s->place);
        c.value = expr(s->value);
        c.body = expr(s->body);
        c.step = stmt(s->step);
        c.invariants.clear(); // proven: nothing to run
        c.decreases = nullptr;
        return &c;
    }

    // A runnable condition (no statements, arms or quantifier parts), as exec code.
    // NOLINTNEXTLINE(misc-no-recursion)
    const hir::Expr* exec_copy(const hir::Expr* e) {
        hir::Expr& c = to_->exprs.emplace_back(*e);
        c.mode = hir::Mode::Exec;
        for (const hir::Expr*& k : c.kids) {
            k = exec_copy(k);
        }
        return &c;
    }

  private:
    // Proven, or only there for the proof: an assert (unless --paranoid keeps it), a ghost let, a
    // lemma called as a statement.
    [[nodiscard]] bool ghost(const hir::Stmt& s) const {
        if (s.kind == hir::StmtKind::Assert) {
            return !options_.paranoid || s.value == nullptr || !hir::runnable(*from_, *s.value);
        }
        if (s.mode != hir::Mode::Exec) {
            return true;
        }
        return s.kind == hir::StmtKind::Let && (*from_)[s.local].mode != hir::Mode::Exec;
    }

    const hir::Module* from_;
    hir::Module* to_;
    Options options_;
    std::map<const hir::Expr*, const hir::Expr*> done_;
};

} // namespace

hir::Module erase(const hir::Module& module, const Options& options) {
    hir::Module out;
    out.types = module.types;
    out.locals = module.locals;
    out.modules = module.modules;
    out.imports = module.imports;
    out.adts = module.adts;
    for (auto& [def, a] : out.adts) {
        a.invariant = {}; // proven, not run: a spec predicate has no place in compiled code
        a.instance_invariants.clear();
    }
    Eraser e(module, out, options);
    for (const hir::Function& f : module.functions) {
        if (f.mode != hir::Mode::Exec) {
            continue; // spec fns and lemmas exist only for the proof
        }
        if (f.is_test() && !options.tests) {
            continue; // keel build and keel run leave test blocks out (keel-test(1))
        }
        hir::Function g = f;
        if (!f.export_name.empty()) { // C's calls check them (keel-trusted(7) EXTERN C)
            for (const hir::Expr* r : f.requires_) {
                g.entry_checks.push_back(e.exec_copy(r));
            }
        }
        g.requires_.clear();
        g.ensures.clear();
        g.decreases.clear();
        g.body = e.expr(f.body);
        out.functions.push_back(std::move(g));
    }
    for (const hir::Const& c : module.consts) {
        hir::Const d = c;
        d.value = e.expr(c.value);
        out.consts.push_back(d);
    }
    return out;
}

namespace {

class Residue {
  public:
    Residue(const hir::Module& m, Options options) : m_(&m), options_(options) {}

    // NOLINTNEXTLINE(misc-no-recursion)
    void expr(const hir::Expr* e, const std::string& where) {
        if (e == nullptr) {
            return;
        }
        if (e->mode != hir::Mode::Exec) {
            problems.push_back(where + ": a " + std::string(hir::mode_name(e->mode)) +
                               " expression remains");
        }
        if (e->kind == hir::ExprKind::Result || e->kind == hir::ExprKind::Old) {
            problems.push_back(where + ": `result` or `old` remains outside a contract");
        }
        if (e->kind == hir::ExprKind::Local && (*m_)[e->local].mode != hir::Mode::Exec) {
            problems.push_back(where + ": a ghost local is read");
        }
        for (const hir::Expr* k : e->kids) {
            expr(k, where);
        }
        for (const hir::Stmt* s : e->stmts) {
            stmt(s, where);
        }
        for (const hir::Arm& arm : e->arms) {
            expr(arm.guard, where);
            expr(arm.body, where);
        }
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    void stmt(const hir::Stmt* s, const std::string& where) {
        if (s == nullptr) {
            return;
        }
        if (s->kind == hir::StmtKind::Assert &&
            (!options_.paranoid || s->value == nullptr || !hir::runnable(*m_, *s->value))) {
            problems.push_back(where + ": an assert remains");
        }
        if (s->mode != hir::Mode::Exec) {
            problems.push_back(where + ": a ghost statement remains");
        }
        if (s->kind == hir::StmtKind::Let && (*m_)[s->local].mode != hir::Mode::Exec) {
            problems.push_back(where + ": a ghost let remains");
        }
        if (!s->invariants.empty() || s->decreases != nullptr) {
            problems.push_back(where + ": a loop invariant or decreases remains");
        }
        expr(s->place, where);
        expr(s->value, where);
        expr(s->body, where);
        stmt(s->step, where);
    }

    std::vector<std::string> problems; // NOLINT(*-non-private-member-variables-in-classes)

  private:
    const hir::Module* m_;
    Options options_;
};

} // namespace

std::vector<std::string> residue(const hir::Module& module, const Options& options) {
    Residue r(module, options);
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        const hir::Function& f = module.functions[i];
        const std::string where = "fn " + std::to_string(i);
        if (f.mode != hir::Mode::Exec) {
            r.problems.push_back(where + ": a " + std::string(hir::mode_name(f.mode)) +
                                 " function remains");
        }
        if (!f.requires_.empty() || !f.ensures.empty() || !f.decreases.empty()) {
            r.problems.push_back(where + ": a contract remains");
        }
        r.expr(f.body, where);
    }
    for (const hir::Const& c : module.consts) {
        r.expr(c.value, "const");
    }
    return std::move(r.problems);
}

} // namespace keel::erase
