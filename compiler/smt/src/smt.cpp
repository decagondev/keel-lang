// Includes its own public header first, which proves the header is self-contained.
#include "keel/smt.h"

#include <z3.h>

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace keel::smt {

std::string z3_version() {
    unsigned major = 0;
    unsigned minor = 0;
    unsigned build = 0;
    unsigned revision = 0;
    Z3_get_version(&major, &minor, &build, &revision);
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(build);
}

namespace {

// The C API reports errors through a handler, not exceptions (ADR-0010). The handler records the
// first error of a check; translation then gives up and the check is Unknown with the message.
thread_local std::string z3_error; // NOLINT(*-avoid-non-const-global-variables)

void on_error(Z3_context ctx, Z3_error_code code) {
    if (z3_error.empty()) {
        z3_error = Z3_get_error_msg(ctx, code);
    }
}

// One check: a fresh context, the query translated into it, and the context freed at the end.
class Z3Check {
  public:
    explicit Z3Check(const Limits& limits) {
        Z3_config cfg = Z3_mk_config();
        Z3_set_param_value(cfg, "model", "true");
        ctx_ = Z3_mk_context(cfg); // not reference-counted: ASTs live until the context goes
        Z3_del_config(cfg);
        Z3_set_error_handler(ctx_, on_error);
        // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer): needs the handler set first
        solver_ = Z3_mk_solver(ctx_);
        Z3_solver_inc_ref(ctx_, solver_);
        Z3_params params = Z3_mk_params(ctx_);
        Z3_params_inc_ref(ctx_, params);
        const auto ms = static_cast<unsigned>(limits.timeout.count());
        Z3_params_set_uint(ctx_, params, Z3_mk_string_symbol(ctx_, "timeout"), ms);
        if (limits.resource_limit != 0) {
            Z3_params_set_uint(ctx_, params, Z3_mk_string_symbol(ctx_, "rlimit"),
                               static_cast<unsigned>(limits.resource_limit));
        }
        Z3_params_set_uint(ctx_, params, Z3_mk_string_symbol(ctx_, "random_seed"), limits.seed);
        Z3_solver_set_params(ctx_, solver_, params);
        Z3_params_dec_ref(ctx_, params);
        int_ = Z3_mk_int_sort(ctx_);
        bool_ = Z3_mk_bool_sort(ctx_);
    }
    Z3Check(const Z3Check&) = delete;
    Z3Check& operator=(const Z3Check&) = delete;
    Z3Check(Z3Check&&) = delete;
    Z3Check& operator=(Z3Check&&) = delete;
    ~Z3Check() {
        Z3_solver_dec_ref(ctx_, solver_);
        Z3_del_context(ctx_);
    }

    SolverResult run(const logic::Query& q) {
        SolverResult r;
        for (const logic::Term a : q.assumptions) {
            Z3_solver_assert(ctx_, solver_, term(a));
        }
        Z3_solver_assert(ctx_, solver_, Z3_mk_not(ctx_, term(q.goal)));
        if (!z3_error.empty()) {
            r.reason = "z3 rejected the query: " + z3_error;
            return r;
        }
        const Z3_lbool answer = Z3_solver_check(ctx_, solver_);
        if (answer == Z3_L_FALSE) {
            r.verdict = Verdict::Valid;
        } else if (answer == Z3_L_TRUE) {
            r.verdict = Verdict::Invalid;
            r.model = model();
        } else {
            r.reason = Z3_solver_get_reason_unknown(ctx_, solver_);
            if (r.reason.empty()) {
                r.reason = "unknown";
            }
        }
        return r;
    }

  private:
    [[nodiscard]] Z3_sort sort(logic::Sort s, unsigned width = 0) {
        if (s == logic::Sort::Bv) {
            return Z3_mk_bv_sort(ctx_, width);
        }
        return s == logic::Sort::Bool ? bool_ : int_;
    }

    // The numbers in an indexed name: `(_ extract 7 0)` gives 7 and 0.
    static std::vector<unsigned> numbers(std::string_view fn) {
        std::vector<unsigned> out;
        bool in = false;
        for (const char c : fn) {
            if (c >= '0' && c <= '9') {
                if (!in) {
                    out.push_back(0);
                }
                out.back() = out.back() * 10 + static_cast<unsigned>(c - '0');
                in = true;
            } else {
                in = false;
            }
        }
        return out;
    }

    // keel-proving(7) BIT-VECTOR PROOFS (KEEL-088): an SMT-LIB bit-vector function, by its name.
    // NOLINTNEXTLINE(readability-function-cognitive-complexity): one case per function
    Z3_ast bitvector(logic::Term t, const std::vector<Z3_ast>& ks) {
        using Binary = Z3_ast (*)(Z3_context, Z3_ast, Z3_ast);
        static const std::map<std::string, Binary, std::less<>> binaries = {
            {"bvand", Z3_mk_bvand},   {"bvor", Z3_mk_bvor},     {"bvxor", Z3_mk_bvxor},
            {"bvadd", Z3_mk_bvadd},   {"bvsub", Z3_mk_bvsub},   {"bvmul", Z3_mk_bvmul},
            {"bvudiv", Z3_mk_bvudiv}, {"bvsdiv", Z3_mk_bvsdiv}, {"bvurem", Z3_mk_bvurem},
            {"bvsrem", Z3_mk_bvsrem}, {"bvshl", Z3_mk_bvshl},   {"bvlshr", Z3_mk_bvlshr},
            {"bvashr", Z3_mk_bvashr}, {"bvult", Z3_mk_bvult},   {"bvule", Z3_mk_bvule},
            {"bvslt", Z3_mk_bvslt},   {"bvsle", Z3_mk_bvsle}};
        const std::string& fn = t->name;
        if (const auto it = binaries.find(fn); it != binaries.end() && ks.size() == 2) {
            return it->second(ctx_, ks[0], ks[1]);
        }
        if (fn == "bvnot" && ks.size() == 1) {
            return Z3_mk_bvnot(ctx_, ks[0]);
        }
        if (fn == "bvneg" && ks.size() == 1) {
            return Z3_mk_bvneg(ctx_, ks[0]);
        }
        const unsigned in = ks.empty() ? 0 : t->kids[0]->width;
        if (fn.starts_with("(_ extract") && ks.size() == 1) {
            const std::vector<unsigned> ix = numbers(fn); // (_ extract hi lo)
            if (ix.size() == 2) {
                return Z3_mk_extract(ctx_, ix[0], ix[1], ks[0]);
            }
        }
        if (fn.starts_with("(_ zero_extend") && ks.size() == 1) {
            return Z3_mk_zero_ext(ctx_, t->width - in, ks[0]);
        }
        if (fn.starts_with("(_ sign_extend") && ks.size() == 1) {
            return Z3_mk_sign_ext(ctx_, t->width - in, ks[0]);
        }
        z3_error = "no bit-vector function `" + fn + "`";
        return Z3_mk_true(ctx_);
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity): terms are trees
    Z3_ast term(logic::Term t) {
        if (bound_.empty()) { // outside binders a term means one thing: translate it once
            if (const auto it = memo_.find(t); it != memo_.end()) {
                return it->second;
            }
            Z3_ast a = translate(t);
            memo_.emplace(t, a);
            return a;
        }
        return translate(t);
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Z3_ast translate(logic::Term t) {
        using logic::Op;
        std::vector<Z3_ast> ks;
        if (t->op != Op::Forall && t->op != Op::Exists) {
            ks.reserve(t->kids.size());
            for (const logic::Term k : t->kids) {
                ks.push_back(term(k));
            }
        }
        // A part Z3 rejected is null (the handler has the reason): build nothing on it, so the
        // query is reported as rejected rather than crashing Z3 (BUG-0064).
        if (std::find(ks.begin(), ks.end(), nullptr) != ks.end()) {
            if (z3_error.empty()) {
                z3_error = "a part of the query could not be built";
            }
            return Z3_mk_true(ctx_);
        }
        const auto n = static_cast<unsigned>(ks.size());
        switch (t->op) {
        case Op::True:
            return Z3_mk_true(ctx_);
        case Op::False:
            return Z3_mk_false(ctx_);
        case Op::Lit:
            return Z3_mk_numeral(ctx_, logic::to_string(t->value).c_str(),
                                 t->sort == logic::Sort::Bv ? sort(t->sort, t->width) : int_);
        case Op::BvApp:
            return bitvector(t, ks);
        case Op::Var:
            return variable(t);
        case Op::App:
            return Z3_mk_app(ctx_, function(t), n, ks.data());
        case Op::Not:
            return Z3_mk_not(ctx_, ks[0]);
        case Op::And:
            return Z3_mk_and(ctx_, n, ks.data());
        case Op::Or:
            return Z3_mk_or(ctx_, n, ks.data());
        case Op::Implies:
            return Z3_mk_implies(ctx_, ks[0], ks[1]);
        case Op::Iff:
            return Z3_mk_iff(ctx_, ks[0], ks[1]);
        case Op::Ite:
            return Z3_mk_ite(ctx_, ks[0], ks[1], ks[2]);
        case Op::Eq:
            return Z3_mk_eq(ctx_, ks[0], ks[1]);
        case Op::Distinct:
            return Z3_mk_distinct(ctx_, n, ks.data());
        case Op::Lt:
            return Z3_mk_lt(ctx_, ks[0], ks[1]);
        case Op::Le:
            return Z3_mk_le(ctx_, ks[0], ks[1]);
        case Op::Add:
            return Z3_mk_add(ctx_, n, ks.data());
        case Op::Sub:
            return Z3_mk_sub(ctx_, n, ks.data());
        case Op::Mul:
            return Z3_mk_mul(ctx_, n, ks.data());
        case Op::Neg:
            return Z3_mk_unary_minus(ctx_, ks[0]);
        case Op::Div:
            return Z3_mk_div(ctx_, ks[0], ks[1]);
        case Op::Mod:
            return Z3_mk_mod(ctx_, ks[0], ks[1]);
        case Op::Forall:
        case Op::Exists:
            return quantifier(t);
        }
        return Z3_mk_true(ctx_);
    }

    // A bound variable is the fresh constant its binder introduced; otherwise it is free.
    Z3_ast variable(logic::Term t) {
        const auto hit = std::find_if(bound_.rbegin(), bound_.rend(),
                                      [&](const auto& b) { return b.first == t->name; });
        if (hit != bound_.rend()) {
            return hit->second;
        }
        const auto found = free_.find(t->name);
        if (found != free_.end()) {
            return found->second;
        }
        Z3_ast c =
            Z3_mk_const(ctx_, Z3_mk_string_symbol(ctx_, t->name.c_str()), sort(t->sort, t->width));
        free_.emplace(t->name, c);
        free_sorts_.emplace(t->name, t->sort);
        return c;
    }

    Z3_func_decl function(logic::Term t) {
        std::vector<Z3_sort> domain;
        domain.reserve(t->arg_sorts.size());
        for (const logic::Sort s : t->arg_sorts) {
            domain.push_back(sort(s));
        }
        return Z3_mk_func_decl(ctx_, Z3_mk_string_symbol(ctx_, t->name.c_str()),
                               static_cast<unsigned>(domain.size()), domain.data(), sort(t->sort));
    }

    // Binders become fresh constants, so a free variable with a binder's name is never captured.
    // NOLINTNEXTLINE(misc-no-recursion)
    Z3_ast quantifier(logic::Term t) {
        std::vector<Z3_app> consts;
        for (const logic::Binder& b : t->binders) {
            Z3_ast c = Z3_mk_fresh_const(ctx_, b.name.c_str(), sort(b.sort, b.width));
            bound_.emplace_back(b.name, c);
            consts.push_back(Z3_to_app(ctx_, c));
        }
        Z3_ast body = term(t->kids[0]);
        std::vector<Z3_pattern> patterns;
        if (t->kids.size() > 1) {
            std::vector<Z3_ast> triggers;
            for (std::size_t i = 1; i < t->kids.size(); ++i) {
                triggers.push_back(term(t->kids[i]));
            }
            patterns.push_back(
                Z3_mk_pattern(ctx_, static_cast<unsigned>(triggers.size()), triggers.data()));
        }
        bound_.resize(bound_.size() - t->binders.size());
        // weight 1, Z3's default and what the SMT-LIB that --smt-out prints means: a weight of 0
        // makes every instance free, so chains of them are never held back (BUG-0049)
        return Z3_mk_quantifier_const(
            ctx_, t->op == logic::Op::Forall, 1, static_cast<unsigned>(consts.size()),
            consts.data(), static_cast<unsigned>(patterns.size()), patterns.data(), body);
    }

    // The value of every free variable in the model (completed: unconstrained ones get one too).
    logic::Assignment model() {
        logic::Assignment out;
        Z3_model m = Z3_solver_get_model(ctx_, solver_);
        if (m == nullptr) {
            return out;
        }
        Z3_model_inc_ref(ctx_, m);
        for (const auto& [name, c] : free_) {
            Z3_ast v = nullptr;
            if (!Z3_model_eval(ctx_, m, c, true, &v) || v == nullptr) {
                continue;
            }
            if (free_sorts_.at(name) == logic::Sort::Bool) {
                out[name] = logic::Value{.sort = logic::Sort::Bool,
                                         .truth = Z3_get_bool_value(ctx_, v) == Z3_L_TRUE};
                continue;
            }
            if (const auto i = parse(Z3_get_numeral_string(ctx_, v))) { // a Bv's: unsigned
                out[name] = logic::Value{.sort = free_sorts_.at(name), .number = *i};
            }
        }
        Z3_model_dec_ref(ctx_, m);
        return out;
    }

    // A decimal numeral, or nothing when it does not fit in 128 bits.
    static std::optional<logic::Int128> parse(std::string_view s) {
        const bool negative = !s.empty() && s[0] == '-';
        if (negative) {
            s.remove_prefix(1);
        }
        logic::Int128 v = 0;
        for (const char c : s) {
            if (c < '0' || c > '9' || __builtin_mul_overflow(v, logic::Int128{10}, &v) ||
                __builtin_add_overflow(v, logic::Int128{c - '0'}, &v)) {
                return std::nullopt;
            }
        }
        return negative ? -v : v;
    }

    Z3_context ctx_ = nullptr;
    Z3_solver solver_ = nullptr;
    Z3_sort int_ = nullptr;
    Z3_sort bool_ = nullptr;
    std::map<std::string, Z3_ast> free_;
    std::map<std::string, logic::Sort> free_sorts_;
    std::vector<std::pair<std::string, Z3_ast>> bound_;
    std::map<logic::Term, Z3_ast> memo_;
};

class Z3Solver final : public ISolver {
  public:
    [[nodiscard]] std::string name() const override { return "z3"; }
    [[nodiscard]] std::string version() const override { return z3_version(); }

    [[nodiscard]] SolverResult check(const logic::Query& query, const Limits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SolverResult r;
        if (const auto problems = logic::well_formed(query); !problems.empty()) {
            r.reason = "ill-formed: " + problems[0];
        } else {
            z3_error.clear();
            Z3Check check(limits);
            r = check.run(query);
        }
        r.time = std::chrono::steady_clock::now() - start;
        return r;
    }
};

} // namespace

std::unique_ptr<ISolver> make_z3_solver() {
    return std::make_unique<Z3Solver>();
}

} // namespace keel::smt
