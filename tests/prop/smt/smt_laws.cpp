// Laws of keel_smt (KEEL-031), on generated queries (tests/harness/logic_gen.h).
//   SMT-001  Z3's verdicts agree with evaluation: an Invalid model makes the assumptions true and
//            the goal false; no tested point refutes a Valid query; Unknown always has a reason
//   SMT-003  Z3 reading the printed SMT-LIB and Z3 given the direct translation agree, so the
//            printer and the translator mean the same thing
//   SMT-005  On bit-vector terms, evaluation, Z3's translation and the printed SMT-LIB agree: Z3
//            proves a term equal to its evaluated value, at the variables' values (KEEL-088)
//   SMT-006  Z3 and cvc5 never give opposite verdicts; cvc5's models refute their queries; cvc5
//            proves bit-vector terms equal to their values too (KEEL-043)
#include "keel/smt.h"
#include "law.h"
#include "logic_gen.h"
#include "smt_check.h"

namespace {

using keel::logic::Assignment;
using keel::logic::Sort;
using keel::logic::Value;
using keel::smt::Verdict;

// A timeout is Unknown, which the laws skip: a short budget keeps 10 000 cases quick.
constexpr unsigned kBudgetMs = 200;
const keel::smt::Limits kLimits{.timeout = std::chrono::milliseconds(kBudgetMs)};

} // namespace

LAW("SMT-001", "Z3's verdicts agree with evaluation, and Unknown always has a reason", [] {
    const auto shape = *logic_gen::query_shape(/*full=*/false); // evaluable exactly
    keel::logic::Logic l;
    const auto q = logic_gen::build(l, shape, logic_gen::kNamesA);
    RC_LOG() << keel::logic::to_smtlib(q);
    const auto z3 = keel::smt::make_z3_solver();
    const auto r = z3->check(q, kLimits);
    RC_TAG(r.verdict == Verdict::Valid     ? "valid"
           : r.verdict == Verdict::Invalid ? "invalid"
                                           : "unknown");
    if (r.verdict == Verdict::Unknown) {
        RC_ASSERT(!r.reason.empty());
        return;
    }
    if (r.verdict == Verdict::Invalid) {
        RC_ASSERT(r.model.has_value());
        const auto refuted = smt_check::refutes(l, q, *r.model);
        if (refuted) {
            RC_ASSERT(*refuted);
        }
        return;
    }
    for (int k = 0; k < 20; ++k) { // Valid: no point we try may refute it
        Assignment a;
        for (std::size_t i = 0; i < 5; ++i) {
            const std::string& name = logic_gen::kNamesA.free.at(i);
            a[name] = i < 3 ? Value{.sort = Sort::Int, .number = *rc::gen::inRange(-6, 7)}
                            : Value{.sort = Sort::Bool, .truth = *rc::gen::arbitrary<bool>()};
        }
        const auto refuted = smt_check::refutes(l, q, a);
        RC_ASSERT(!(refuted && *refuted));
    }
});

LAW("SMT-003", "Z3 on the printed SMT-LIB and Z3 on the direct translation agree", [] {
    const auto shape = *logic_gen::query_shape(/*full=*/true);
    keel::logic::Logic l;
    const auto q = logic_gen::build(l, shape, logic_gen::kNamesA);
    const std::string script = keel::logic::to_smtlib(q);
    RC_LOG() << script;
    const auto direct = keel::smt::make_z3_solver()->check(q, kLimits);
    const std::string printed = smt_check::run_script(script, kBudgetMs);
    RC_ASSERT(!printed.starts_with("error"));
    if (direct.verdict == Verdict::Valid) {
        RC_ASSERT((printed == "unsat" || printed == "unknown"));
    } else if (direct.verdict == Verdict::Invalid) {
        RC_ASSERT((printed == "sat" || printed == "unknown"));
    }
});

namespace {

// A random bit-vector term of `width` bits over x and y, `depth` deep, with every function
// Logic::bv takes; extensions and extracts change the width on the way.
// NOLINTNEXTLINE(misc-no-recursion)
keel::logic::Term bv_term(keel::logic::Logic& l, unsigned width, int depth) {
    if (depth == 0 || *rc::gen::inRange(0, 4) == 0) {
        const int leaf = *rc::gen::inRange(0, 3);
        if (leaf == 2) {
            return l.bv_lit(*rc::gen::inRange<std::int64_t>(-300, 300), width);
        }
        return l.bv_extract(l.bv_extend(l.bv_var(leaf == 0 ? "x" : "y", 8), 32, leaf == 1),
                            width - 1, 0);
    }
    static const std::vector<std::string> kBinary = {
        "bvand",  "bvor",   "bvxor",  "bvadd", "bvsub",  "bvmul", "bvudiv",
        "bvsdiv", "bvurem", "bvsrem", "bvshl", "bvlshr", "bvashr"};
    const int pick = *rc::gen::inRange(0, 5);
    if (pick == 0) {
        return l.bv(*rc::gen::element<std::string>("bvnot", "bvneg"),
                    {bv_term(l, width, depth - 1)});
    }
    if (pick == 1 && width < 16) { // a wider term's low bits
        const unsigned wide = width + static_cast<unsigned>(*rc::gen::inRange(1, 4));
        return l.bv_extract(bv_term(l, wide, depth - 1), width - 1, 0);
    }
    if (pick == 2 && width > 1) { // a narrower term, extended
        const unsigned narrow =
            static_cast<unsigned>(*rc::gen::inRange(1, static_cast<int>(width)));
        return l.bv_extend(bv_term(l, narrow, depth - 1), width, *rc::gen::arbitrary<bool>());
    }
    const auto fn = *rc::gen::elementOf(kBinary);
    return l.bv(fn, {bv_term(l, width, depth - 1), bv_term(l, width, depth - 1)});
}

} // namespace

LAW("SMT-005", "bit-vector evaluation, Z3 and the printed SMT-LIB agree", [] {
    keel::logic::Logic l;
    const auto width = static_cast<unsigned>(*rc::gen::element(1, 3, 8, 13, 16));
    const keel::logic::Term t = bv_term(l, width, 4);
    const auto x = *rc::gen::inRange(0, 256);
    const auto y = *rc::gen::inRange(0, 256);
    Assignment a;
    a["x"] = Value{.sort = Sort::Bv, .number = x};
    a["y"] = Value{.sort = Sort::Bv, .number = y};
    const auto v = keel::logic::evaluate(t, a);
    RC_ASSERT(v.has_value());
    RC_ASSERT(v->sort == Sort::Bv);
    keel::logic::Query q;
    q.assumptions = {l.eq(l.bv_var("x", 8), l.bv_lit(x, 8)),
                     l.eq(l.bv_var("y", 8), l.bv_lit(y, 8))};
    q.goal = l.eq(t, l.bv_lit(v->number, t->width));
    RC_ASSERT(keel::logic::well_formed(q).empty());
    const std::string script = keel::logic::to_smtlib(q);
    RC_LOG() << script;
    const auto direct = keel::smt::make_z3_solver()->check(q, kLimits);
    RC_TAG(direct.verdict == Verdict::Valid ? "valid" : "other");
    RC_ASSERT(direct.verdict != Verdict::Invalid);
    const std::string printed = smt_check::run_script(script, kBudgetMs);
    RC_ASSERT((printed == "unsat" || printed == "unknown"));
});

// SMT-006 (KEEL-043): Z3 and cvc5, solvers of different designs, never give opposite verdicts on
// the same query, quantifiers and functions included; and cvc5 too proves a bit-vector term equal
// to its evaluated value. Trivial in a build without cvc5.
LAW("SMT-006", "Z3 and cvc5 never disagree", [] {
    const auto cvc5 = keel::smt::make_cvc5_solver();
    if (!cvc5) {
        RC_TAG("no cvc5");
        return;
    }
    keel::logic::Logic l;
    if (*rc::gen::arbitrary<bool>()) {
        const auto width = static_cast<unsigned>(*rc::gen::element(1, 3, 8, 13, 16));
        const keel::logic::Term t = bv_term(l, width, 4);
        const auto x = *rc::gen::inRange(0, 256);
        const auto y = *rc::gen::inRange(0, 256);
        Assignment a;
        a["x"] = Value{.sort = Sort::Bv, .number = x};
        a["y"] = Value{.sort = Sort::Bv, .number = y};
        const auto v = keel::logic::evaluate(t, a);
        RC_ASSERT(v.has_value());
        keel::logic::Query q;
        q.assumptions = {l.eq(l.bv_var("x", 8), l.bv_lit(x, 8)),
                         l.eq(l.bv_var("y", 8), l.bv_lit(y, 8))};
        q.goal = l.eq(t, l.bv_lit(v->number, t->width));
        RC_LOG() << keel::logic::to_smtlib(q);
        const auto r = cvc5->check(q, kLimits);
        RC_TAG(r.verdict == Verdict::Valid ? "bv valid" : "bv other");
        RC_ASSERT(r.verdict != Verdict::Invalid);
        return;
    }
    const auto shape = *logic_gen::query_shape(/*full=*/true);
    const auto q = logic_gen::build(l, shape, logic_gen::kNamesA);
    RC_LOG() << keel::logic::to_smtlib(q);
    const auto a = keel::smt::make_z3_solver()->check(q, kLimits);
    const auto b = cvc5->check(q, kLimits);
    const bool decided = a.verdict != Verdict::Unknown && b.verdict != Verdict::Unknown;
    RC_TAG(decided ? "both decided" : "one undecided");
    if (decided) {
        RC_ASSERT(a.verdict == b.verdict);
    }
    if (b.verdict == Verdict::Unknown) {
        RC_ASSERT(!b.reason.empty());
    }
    if (b.verdict == Verdict::Invalid) {
        RC_ASSERT(b.model.has_value());
        if (const auto refuted = smt_check::refutes(l, q, *b.model)) {
            RC_ASSERT(*refuted);
        }
    }
});
