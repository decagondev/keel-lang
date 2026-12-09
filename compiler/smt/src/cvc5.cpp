// cvc5 through its C API (keel-prove(1) CROSS-CHECKING, KEEL-043): the second solver, of a
// different design from Z3, checking its answers. It passes the same conformance suite
// (tests/harness/smt_conformance.h) and agrees with Z3 on random queries (law SMT-004).
#include "keel/smt.h"

#include <cvc5/c/cvc5.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace keel::smt {

std::string cvc5_version() {
    static const std::string v = [] {
        Cvc5TermManager* tm = cvc5_term_manager_new();
        Cvc5* s = cvc5_new(tm);
        std::string out = cvc5_get_version(s);
        cvc5_delete(s);
        cvc5_term_manager_delete(tm);
        return out;
    }();
    return v;
}

namespace {

std::mutex& cvc5_lock() {
    static std::mutex m;
    return m;
}

// cvc5's C API has no error returns: a misuse prints a message and exits the process. So every
// term built here is well-formed by construction: the query passed logic::well_formed (as Z3's
// does), an n-ary operator with fewer operands than cvc5 takes is built as what it means, and
// what this translation cannot express is an error of its own, which makes the check Unknown
// before cvc5 sees anything.
class Cvc5Check {
  public:
    explicit Cvc5Check(const Limits& limits)
        : tm_(cvc5_term_manager_new()), s_(cvc5_new(tm_)), int_(cvc5_get_integer_sort(tm_)),
          bool_(cvc5_get_boolean_sort(tm_)) {
        cvc5_set_option(s_, "produce-models", "true");
        cvc5_set_option(s_, "tlimit-per", std::to_string(limits.timeout.count()).c_str());
        if (limits.resource_limit != 0) {
            cvc5_set_option(s_, "rlimit-per", std::to_string(limits.resource_limit).c_str());
        }
        cvc5_set_option(s_, "seed", std::to_string(limits.seed).c_str());
    }
    Cvc5Check(const Cvc5Check&) = delete;
    Cvc5Check& operator=(const Cvc5Check&) = delete;
    Cvc5Check(Cvc5Check&&) = delete;
    Cvc5Check& operator=(Cvc5Check&&) = delete;
    ~Cvc5Check() {
        cvc5_delete(s_);
        cvc5_term_manager_delete(tm_);
    }

    SolverResult run(const logic::Query& q) {
        SolverResult r;
        std::vector<Cvc5Term> asserted;
        for (const logic::Term a : q.assumptions) {
            asserted.push_back(term(a));
        }
        asserted.push_back(mk(CVC5_KIND_NOT, {term(q.goal)}));
        if (!error_.empty()) {
            r.reason = "cvc5 cannot take the query: " + error_;
            return r;
        }
        for (const Cvc5Term t : asserted) {
            cvc5_assert_formula(s_, t);
        }
        const Cvc5Result answer = cvc5_check_sat(s_);
        if (cvc5_result_is_unsat(answer)) {
            r.verdict = Verdict::Valid;
        } else if (cvc5_result_is_sat(answer)) {
            r.verdict = Verdict::Invalid;
            r.model = model();
        } else {
            r.reason = reason(cvc5_result_get_unknown_explanation(answer));
        }
        return r;
    }

  private:
    // Why cvc5 gave up, in Z3's words where they mean the same: "timeout".
    static std::string reason(Cvc5UnknownExplanation e) {
        if (e == CVC5_UNKNOWN_EXPLANATION_TIMEOUT || e == CVC5_UNKNOWN_EXPLANATION_RESOURCEOUT) {
            return "timeout";
        }
        std::string s = cvc5_unknown_explanation_to_string(e);
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return c == '_' ? ' ' : static_cast<char>(std::tolower(c));
        });
        return s.empty() ? "unknown" : s;
    }

    Cvc5Term mk(Cvc5Kind kind, const std::vector<Cvc5Term>& args) {
        return cvc5_mk_term(tm_, kind, args.size(), args.data());
    }

    [[nodiscard]] Cvc5Sort sort(logic::Sort s, unsigned width = 0) {
        if (s == logic::Sort::Bv) {
            if (width == 0) {
                error_ = "a bit-vector of no width";
                return int_;
            }
            return cvc5_mk_bv_sort(tm_, width);
        }
        return s == logic::Sort::Bool ? bool_ : int_;
    }

    // An n-ary operator, built as what it means when it has fewer operands than cvc5 takes.
    Cvc5Term nary(Cvc5Kind kind, const std::vector<Cvc5Term>& ks, Cvc5Term none) {
        if (ks.empty()) {
            return none;
        }
        return ks.size() == 1 ? ks[0] : mk(kind, ks);
    }

    // The numbers in an indexed name: `(_ extract 7 0)` gives 7 and 0.
    static std::vector<std::uint32_t> numbers(std::string_view fn) {
        std::vector<std::uint32_t> out;
        bool in = false;
        for (const char c : fn) {
            if (c >= '0' && c <= '9') {
                if (!in) {
                    out.push_back(0);
                }
                out.back() = out.back() * 10 + static_cast<std::uint32_t>(c - '0');
                in = true;
            } else {
                in = false;
            }
        }
        return out;
    }

    Cvc5Term indexed(Cvc5Kind kind, std::vector<std::uint32_t> ix, Cvc5Term k) {
        Cvc5Op op = cvc5_mk_op(tm_, kind, ix.size(), ix.data());
        return cvc5_mk_term_from_op(tm_, op, 1, &k);
    }

    // keel-proving(7) BIT-VECTOR PROOFS (KEEL-088): an SMT-LIB bit-vector function, by its name.
    Cvc5Term bitvector(logic::Term t, const std::vector<Cvc5Term>& ks) {
        static const std::map<std::string, Cvc5Kind, std::less<>> binaries = {
            {"bvand", CVC5_KIND_BITVECTOR_AND},   {"bvor", CVC5_KIND_BITVECTOR_OR},
            {"bvxor", CVC5_KIND_BITVECTOR_XOR},   {"bvadd", CVC5_KIND_BITVECTOR_ADD},
            {"bvsub", CVC5_KIND_BITVECTOR_SUB},   {"bvmul", CVC5_KIND_BITVECTOR_MULT},
            {"bvudiv", CVC5_KIND_BITVECTOR_UDIV}, {"bvsdiv", CVC5_KIND_BITVECTOR_SDIV},
            {"bvurem", CVC5_KIND_BITVECTOR_UREM}, {"bvsrem", CVC5_KIND_BITVECTOR_SREM},
            {"bvshl", CVC5_KIND_BITVECTOR_SHL},   {"bvlshr", CVC5_KIND_BITVECTOR_LSHR},
            {"bvashr", CVC5_KIND_BITVECTOR_ASHR}, {"bvult", CVC5_KIND_BITVECTOR_ULT},
            {"bvule", CVC5_KIND_BITVECTOR_ULE},   {"bvslt", CVC5_KIND_BITVECTOR_SLT},
            {"bvsle", CVC5_KIND_BITVECTOR_SLE}};
        const std::string& fn = t->name;
        if (const auto it = binaries.find(fn); it != binaries.end() && ks.size() == 2) {
            return mk(it->second, ks);
        }
        if (fn == "bvnot" && ks.size() == 1) {
            return mk(CVC5_KIND_BITVECTOR_NOT, ks);
        }
        if (fn == "bvneg" && ks.size() == 1) {
            return mk(CVC5_KIND_BITVECTOR_NEG, ks);
        }
        const unsigned in = ks.empty() ? 0 : t->kids[0]->width;
        if (fn.starts_with("(_ extract") && ks.size() == 1) {
            const std::vector<std::uint32_t> ix = numbers(fn); // (_ extract hi lo)
            if (ix.size() == 2 && ix[0] >= ix[1] && ix[0] < in) {
                return indexed(CVC5_KIND_BITVECTOR_EXTRACT, ix, ks[0]);
            }
        }
        if (fn.starts_with("(_ zero_extend") && ks.size() == 1 && t->width >= in) {
            return indexed(CVC5_KIND_BITVECTOR_ZERO_EXTEND, {t->width - in}, ks[0]);
        }
        if (fn.starts_with("(_ sign_extend") && ks.size() == 1 && t->width >= in) {
            return indexed(CVC5_KIND_BITVECTOR_SIGN_EXTEND, {t->width - in}, ks[0]);
        }
        error_ = "no bit-vector function `" + fn + "`";
        return cvc5_mk_true(tm_);
    }

    // NOLINTNEXTLINE(misc-no-recursion): terms are trees
    Cvc5Term term(logic::Term t) {
        if (bound_.empty()) { // outside binders a term means one thing: translate it once
            if (const auto it = memo_.find(t); it != memo_.end()) {
                return it->second;
            }
            const Cvc5Term a = translate(t);
            memo_.emplace(t, a);
            return a;
        }
        return translate(t);
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    Cvc5Term translate(logic::Term t) {
        using logic::Op;
        if (!error_.empty()) {
            return cvc5_mk_true(tm_); // the check is Unknown already: build nothing more
        }
        std::vector<Cvc5Term> ks;
        if (t->op != Op::Forall && t->op != Op::Exists) {
            ks.reserve(t->kids.size());
            for (const logic::Term k : t->kids) {
                ks.push_back(term(k));
            }
        }
        switch (t->op) {
        case Op::True:
            return cvc5_mk_true(tm_);
        case Op::False:
            return cvc5_mk_false(tm_);
        case Op::Lit:
            if (t->sort == logic::Sort::Bv) {
                return cvc5_mk_bv(tm_, t->width, logic::to_string(t->value).c_str(), 10);
            }
            return cvc5_mk_integer(tm_, logic::to_string(t->value).c_str());
        case Op::BvApp:
            return bitvector(t, ks);
        case Op::Var:
            return variable(t);
        case Op::App:
            return apply(t, ks);
        case Op::Not:
            return mk(CVC5_KIND_NOT, ks);
        case Op::And:
            return nary(CVC5_KIND_AND, ks, cvc5_mk_true(tm_));
        case Op::Or:
            return nary(CVC5_KIND_OR, ks, cvc5_mk_false(tm_));
        case Op::Implies:
            return mk(CVC5_KIND_IMPLIES, ks);
        case Op::Iff:
        case Op::Eq:
            return mk(CVC5_KIND_EQUAL, ks);
        case Op::Ite:
            return mk(CVC5_KIND_ITE, ks);
        case Op::Distinct:
            return ks.size() < 2 ? cvc5_mk_true(tm_) : mk(CVC5_KIND_DISTINCT, ks);
        case Op::Lt:
            return mk(CVC5_KIND_LT, ks);
        case Op::Le:
            return mk(CVC5_KIND_LEQ, ks);
        case Op::Add:
            return nary(CVC5_KIND_ADD, ks, cvc5_mk_integer_int64(tm_, 0));
        case Op::Sub:
            return nary(CVC5_KIND_SUB, ks, cvc5_mk_integer_int64(tm_, 0));
        case Op::Mul:
            return nary(CVC5_KIND_MULT, ks, cvc5_mk_integer_int64(tm_, 1));
        case Op::Neg:
            return mk(CVC5_KIND_NEG, ks);
        case Op::Div:
            return mk(CVC5_KIND_INTS_DIVISION, ks);
        case Op::Mod:
            return mk(CVC5_KIND_INTS_MODULUS, ks);
        case Op::Forall:
        case Op::Exists:
            return quantifier(t);
        }
        return cvc5_mk_true(tm_);
    }

    // A bound variable is the one its binder introduced; otherwise it is free.
    Cvc5Term variable(logic::Term t) {
        const auto hit = std::find_if(bound_.rbegin(), bound_.rend(),
                                      [&](const auto& b) { return b.first == t->name; });
        if (hit != bound_.rend()) {
            return hit->second;
        }
        const auto found = free_.find(t->name);
        if (found != free_.end()) {
            return found->second;
        }
        const Cvc5Term c = cvc5_mk_const(tm_, sort(t->sort, t->width), t->name.c_str());
        free_.emplace(t->name, c);
        free_sorts_.emplace(t->name, t->sort);
        return c;
    }

    // An uninterpreted function's application; with no arguments, a constant of its sort.
    Cvc5Term apply(logic::Term t, const std::vector<Cvc5Term>& ks) {
        if (ks.empty()) {
            return variable(t);
        }
        const std::string key = t->name + "/" + std::to_string(ks.size());
        auto it = functions_.find(key);
        if (it == functions_.end()) {
            std::vector<Cvc5Sort> domain;
            domain.reserve(t->arg_sorts.size());
            for (const logic::Sort s : t->arg_sorts) {
                domain.push_back(sort(s));
            }
            const Cvc5Sort fs = cvc5_mk_fun_sort(tm_, domain.size(), domain.data(), sort(t->sort));
            it = functions_.emplace(key, cvc5_mk_const(tm_, fs, t->name.c_str())).first;
        }
        std::vector<Cvc5Term> args{it->second};
        args.insert(args.end(), ks.begin(), ks.end());
        return mk(CVC5_KIND_APPLY_UF, args);
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    Cvc5Term quantifier(logic::Term t) {
        std::vector<Cvc5Term> vars;
        for (const logic::Binder& b : t->binders) {
            const Cvc5Term v = cvc5_mk_var(tm_, sort(b.sort, b.width), b.name.c_str());
            bound_.emplace_back(b.name, v);
            vars.push_back(v);
        }
        const Cvc5Term body = term(t->kids[0]);
        std::vector<Cvc5Term> triggers;
        for (std::size_t i = 1; i < t->kids.size(); ++i) {
            triggers.push_back(term(t->kids[i]));
        }
        bound_.resize(bound_.size() - t->binders.size());
        if (vars.empty()) {
            return body;
        }
        std::vector<Cvc5Term> args{mk(CVC5_KIND_VARIABLE_LIST, vars), body};
        if (!triggers.empty()) {
            args.push_back(mk(CVC5_KIND_INST_PATTERN_LIST, {mk(CVC5_KIND_INST_PATTERN, triggers)}));
        }
        return mk(t->op == logic::Op::Forall ? CVC5_KIND_FORALL : CVC5_KIND_EXISTS, args);
    }

    // The value of every free variable in the model.
    logic::Assignment model() {
        logic::Assignment out;
        for (const auto& [name, c] : free_) {
            const Cvc5Term v = cvc5_get_value(s_, c);
            const logic::Sort s = free_sorts_.at(name);
            if (s == logic::Sort::Bool) {
                out[name] = logic::Value{.sort = s, .truth = cvc5_term_get_boolean_value(v)};
                continue;
            }
            // a buffer of cvc5's, one per thread, valid until the next call: copied at once
            const std::string text = s == logic::Sort::Bv ? cvc5_term_get_bv_value(v, 10)
                                                          : cvc5_term_get_integer_value(v);
            if (const auto i = parse(text)) { // a Bv's: unsigned
                out[name] = logic::Value{.sort = s, .number = *i};
            }
        }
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

    Cvc5TermManager* tm_;
    Cvc5* s_;
    Cvc5Sort int_;
    Cvc5Sort bool_;
    std::string error_;
    std::map<std::string, Cvc5Term> free_;
    std::map<std::string, logic::Sort> free_sorts_;
    std::map<std::string, Cvc5Term> functions_;
    std::vector<std::pair<std::string, Cvc5Term>> bound_;
    std::map<logic::Term, Cvc5Term> memo_;
};

class Cvc5Solver final : public ISolver {
  public:
    [[nodiscard]] std::string name() const override { return "cvc5"; }
    [[nodiscard]] std::string version() const override { return cvc5_version(); }

    [[nodiscard]] SolverResult check(const logic::Query& query, const Limits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SolverResult r;
        if (const auto problems = logic::well_formed(query); !problems.empty()) {
            r.reason = "ill-formed: " + problems[0];
        } else {
            // One check at a time in the process: cvc5 1.3.1 corrupts the heap when solver
            // instances are built and run on several threads at once, each with its own term
            // manager (BUG-0061; upstream cvc5/cvc5#10256). cvc5 only cross-checks and replays
            // (--cross, --stability, the nightly lane), so the lost parallelism costs little.
            const std::lock_guard<std::mutex> one(cvc5_lock());
            Cvc5Check check(limits);
            r = check.run(query);
        }
        r.time = std::chrono::steady_clock::now() - start;
        return r;
    }
};

} // namespace

std::unique_ptr<ISolver> make_cvc5_solver() {
    return std::make_unique<Cvc5Solver>();
}

} // namespace keel::smt
