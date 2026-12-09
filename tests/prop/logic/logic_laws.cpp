// Laws of the logic IR (KEEL-030), on generated queries (tests/harness/logic_gen.h).
//   LOGIC-001  normalize is idempotent
//   LOGIC-002  alpha-equivalent queries normalize to the same query
//   LOGIC-003  normalize preserves meaning: under any assignment (renamed with it), the query has
//              the same value before and after
#include "keel/logic.h"
#include "law.h"
#include "logic_gen.h"

#include <map>
#include <string>

namespace {

using keel::logic::Assignment;
using keel::logic::Int128;
using keel::logic::Query;
using keel::logic::Sort;
using keel::logic::Value;

bool same(const Query& a, const Query& b) {
    return a.goal == b.goal && a.assumptions == b.assumptions;
}

// The query as one formula: assumptions => goal.
keel::logic::Term whole(keel::logic::Logic& l, const Query& q) {
    return l.implies(l.all(q.assumptions), q.goal);
}

} // namespace

LAW("LOGIC-001", "normalize is idempotent", [] {
    const auto shape = *logic_gen::query_shape();
    keel::logic::Logic l;
    const Query q = logic_gen::build(l, shape, logic_gen::kNamesA);
    const Query once = keel::logic::normalize(l, q);
    const Query twice = keel::logic::normalize(l, once);
    RC_LOG() << "input:\n"
             << keel::logic::to_smtlib(q) << "once:\n"
             << keel::logic::to_smtlib(once) << "twice:\n"
             << keel::logic::to_smtlib(twice);
    RC_ASSERT(same(once, twice));
});

LAW("LOGIC-002", "alpha-equivalent queries normalize to the same query", [] {
    const auto shape = *logic_gen::query_shape();
    keel::logic::Logic l;
    const Query a = logic_gen::build(l, shape, logic_gen::kNamesA);
    const Query b = logic_gen::build(l, shape, logic_gen::kNamesB);
    RC_LOG() << keel::logic::to_smtlib(a.goal) << "\n" << keel::logic::to_smtlib(b.goal);
    RC_ASSERT(same(keel::logic::normalize(l, a), keel::logic::normalize(l, b)));
});

LAW("LOGIC-003", "normalize preserves meaning under every assignment", [] {
    const auto shape = *logic_gen::query_shape();
    keel::logic::Logic l;
    const Query q = logic_gen::build(l, shape, logic_gen::kNamesA);
    std::map<std::string, std::string> renaming;
    const Query n = keel::logic::normalize(l, q, &renaming);
    Assignment before;
    for (std::size_t i = 0; i < 5; ++i) {
        const std::string& name = logic_gen::kNamesA.free.at(i);
        before[name] = i < 3 ? Value{.sort = Sort::Int, .number = *rc::gen::inRange(-4, 5)}
                             : Value{.sort = Sort::Bool, .truth = *rc::gen::arbitrary<bool>()};
    }
    Assignment after;
    for (const auto& [old_name, new_name] : renaming) {
        after[new_name] = before.at(old_name);
    }
    keel::logic::EvalOptions opts;
    opts.domain = std::pair<Int128, Int128>{-2, 2};
    for (int x = -300; x <= 300; ++x) { // f(x) = 2x - 1
        opts.functions["f"][{x}] = Value{.sort = Sort::Int, .number = 2 * x - 1};
    }
    const auto v1 = keel::logic::evaluate(whole(l, q), before, opts);
    const auto v2 = keel::logic::evaluate(whole(l, n), after, opts);
    RC_LOG() << keel::logic::to_smtlib(q.goal) << "\n" << keel::logic::to_smtlib(n.goal);
    RC_TAG(v1.has_value() && v2.has_value() ? "decided" : "undecided");
    if (v1 && v2) {
        RC_ASSERT(*v1 == *v2);
    }
});
