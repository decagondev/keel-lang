// Unit tests for keel_smt (KEEL-031): the conformance suite on Z3, Z3 accepting the SMT-LIB
// printer's output (KEEL-030's acceptance), timeouts, ill-formed queries and models.
#include "keel/smt.h"
#include "smt_check.h"
#include "smt_conformance.h"

#include <doctest/doctest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

using keel::logic::Logic;
using keel::logic::Query;
using keel::logic::Sort;
using keel::smt::Verdict;

namespace {
const char* verdict_name(Verdict v) {
    return v == Verdict::Valid ? "valid" : v == Verdict::Invalid ? "invalid" : "unknown";
}
} // namespace

TEST_CASE("conformance: Z3 gives every case its verdict, and its models are counterexamples") {
    const auto cases = smt_conformance::cases();
    CHECK(cases.size() >= 50);
    const auto z3 = keel::smt::make_z3_solver();
    for (const auto& c : cases) {
        Logic l;
        const Query q = c.build(l);
        const auto r = z3->check(q, {});
        INFO(c.name, ": got ", verdict_name(r.verdict), " ", r.reason);
        CHECK(r.verdict == c.expected);
        if (r.verdict == Verdict::Invalid) {
            REQUIRE(r.model.has_value());
            if (const auto refuted = smt_check::refutes(l, q, *r.model)) {
                CHECK(*refuted); // the model really is a counterexample
            }
        }
    }
}

TEST_CASE("Z3 reads the SMT-LIB printer's output, with the same verdicts (KEEL-030)") {
    for (const auto& c : smt_conformance::cases()) {
        Logic l;
        const Query q = c.build(l);
        const std::string script = keel::logic::to_smtlib(q);
        INFO(c.name, "\n", script);
        CHECK(smt_check::run_script(script) == (c.expected == Verdict::Valid ? "unsat" : "sat"));
    }
}

TEST_CASE("a query the solver cannot decide in time is Unknown, with a reason") {
    Logic l;
    const auto x = l.var("x", Sort::Int);
    const auto y = l.var("y", Sort::Int);
    const auto z = l.var("z", Sort::Int);
    const auto cube = [&](keel::logic::Term t) { return l.mul({t, t, t}); };
    // x^3 + y^3 = z^3 has no positive solution (Fermat, n = 3): far beyond a 50 ms budget.
    const Query fermat{.assumptions = {l.lt(l.lit(0), x), l.lt(l.lit(0), y), l.lt(l.lit(0), z)},
                       .goal = l.distinct({l.add({cube(x), cube(y)}), cube(z)})};
    const auto z3 = keel::smt::make_z3_solver();
    const auto r = z3->check(fermat, {.timeout = std::chrono::milliseconds(50)});
    CHECK(r.verdict == Verdict::Unknown);
    CHECK(!r.reason.empty());
    CHECK(r.time < std::chrono::seconds(10));
}

TEST_CASE("an ill-formed query is Unknown with the reason, not a crash") {
    Logic l;
    const Query q{.assumptions = {l.var("x", Sort::Bool)},
                  .goal = l.le(l.var("x", Sort::Int), l.lit(1))};
    const auto r = keel::smt::make_z3_solver()->check(q, {});
    CHECK(r.verdict == Verdict::Unknown);
    CHECK(r.reason == "ill-formed: `x` is used as both Bool and Int");
    CHECK(keel::smt::make_z3_solver()->check(Query{}, {}).reason ==
          "ill-formed: the query has no goal");
}

TEST_CASE("a part Z3 rejects makes the query Unknown with Z3's reason, not a crash (BUG-0064)") {
    Logic l;
    const keel::logic::Term i = l.var("i", Sort::Int);
    // a bare variable as a trigger: the logic keeps it, Z3 refuses it as a pattern
    const keel::logic::Term q = l.forall({keel::logic::Binder{"i", Sort::Int}},
                                         l.le(l.lit(0), l.app("f", {i}, Sort::Int)), {i});
    const Query query{.goal = l.all({q, l.var("p", Sort::Bool)})}; // inside an `and`, as found
    const auto r = keel::smt::make_z3_solver()->check(query, {});
    CHECK(r.verdict == Verdict::Unknown);
    CHECK(r.reason.rfind("z3 rejected the query: ", 0) == 0);
}

TEST_CASE("models give every free variable a value, and name, version and determinism") {
    Logic l;
    const auto x = l.var("x", Sort::Int);
    const Query q{.assumptions = {l.var("unused", Sort::Bool)}, .goal = l.lt(x, l.lit(0))};
    const auto z3 = keel::smt::make_z3_solver();
    const auto r = z3->check(q, {});
    REQUIRE(r.verdict == Verdict::Invalid);
    CHECK(r.model->contains("x"));
    CHECK(r.model->contains("unused"));
    CHECK(r.model->at("x").number >= 0);
    CHECK(z3->name() == "z3");
    CHECK(z3->version() == keel::smt::z3_version());
    for (int i = 0; i < 3; ++i) { // a fresh context each time: the same answer each time
        CHECK(z3->check(q, {}).model == r.model);
    }
}

// ---- cvc5 (KEEL-043): optional, so these pass trivially in a build without it.

TEST_CASE("conformance: cvc5 gives every case its verdict, and its models are counterexamples") {
    const auto cvc5 = keel::smt::make_cvc5_solver();
    if (!cvc5) {
        CHECK(keel::smt::cvc5_version().empty());
        return;
    }
    for (const auto& c : smt_conformance::cases()) {
        Logic l;
        const Query q = c.build(l);
        const auto r = cvc5->check(q, {});
        INFO(c.name, ": got ", verdict_name(r.verdict), " ", r.reason);
        CHECK(r.verdict == c.expected);
        if (r.verdict == Verdict::Invalid) {
            REQUIRE(r.model.has_value());
            if (const auto refuted = smt_check::refutes(l, q, *r.model)) {
                CHECK(*refuted);
            }
        }
    }
}

TEST_CASE("cvc5: timeouts, ill-formed queries, degenerate operators, name and version") {
    const auto cvc5 = keel::smt::make_cvc5_solver();
    if (!cvc5) {
        return;
    }
    CHECK(cvc5->name() == "cvc5");
    CHECK(cvc5->version().starts_with("1.3"));
    Logic l;
    const auto x = l.var("x", Sort::Int);
    const auto y = l.var("y", Sort::Int);
    const auto z = l.var("z", Sort::Int);
    const auto cube = [&](keel::logic::Term t) { return l.mul({t, t, t}); };
    const Query fermat{.assumptions = {l.lt(l.lit(0), x), l.lt(l.lit(0), y), l.lt(l.lit(0), z)},
                       .goal = l.distinct({l.add({cube(x), cube(y)}), cube(z)})};
    const auto slow = cvc5->check(fermat, {.timeout = std::chrono::milliseconds(50)});
    CHECK(slow.verdict == Verdict::Unknown);
    CHECK(slow.reason == "timeout"); // as Z3 says it: W0100's notes name it
    CHECK(slow.time < std::chrono::seconds(10));
    const auto spent = // out of resources, which Z3 also calls a timeout
        cvc5->check(fermat, {.timeout = std::chrono::seconds(20), .resource_limit = 2000});
    CHECK(spent.verdict == Verdict::Unknown);
    CHECK(spent.reason == "timeout");

    const Query bad{.assumptions = {l.var("p", Sort::Bool)},
                    .goal = l.le(l.var("p", Sort::Int), l.lit(1))};
    CHECK(cvc5->check(bad, {}).reason == "ill-formed: `p` is used as both Bool and Int");

    // cvc5 exits the process on an n-ary operator with too few operands: keel builds what they
    // mean instead. and() is true, or() false, a sum of one is that one (the logic IR's own
    // constructors simplify most of these away first).
    CHECK(cvc5->check(Query{.goal = l.all({})}, {}).verdict == Verdict::Valid);
    CHECK(cvc5->check(Query{.goal = l.any({})}, {}).verdict == Verdict::Invalid);
    CHECK(cvc5->check(Query{.goal = l.eq(l.add({x}), x)}, {}).verdict == Verdict::Valid);

    const Query neg{.assumptions = {}, .goal = l.lt(x, l.lit(0))};
    const auto r = cvc5->check(neg, {});
    REQUIRE(r.verdict == Verdict::Invalid);
    CHECK(r.model->at("x").number >= 0);
    for (int i = 0; i < 3; ++i) {
        CHECK(cvc5->check(neg, {}).model == r.model); // a fresh solver each time
    }
}

TEST_CASE("cvc5 from many threads at once: every model's values right") {
    if (!keel::smt::make_cvc5_solver()) {
        return;
    }
    // keel-prove(1) -j: each worker has its own cvc5, and they run at once (BUG-0061 looked for a
    // race here). Each thread refutes x == k and reads x's value from the model, many times.
    std::atomic<int> wrong{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&wrong, t] {
            const auto cvc5 = keel::smt::make_cvc5_solver();
            for (int k = 0; k < 150; ++k) {
                Logic l;
                const auto x = l.var("x", Sort::Int);
                const std::int64_t want = 1000000007LL * (t + 1) + k;
                const Query q{.assumptions = {l.eq(x, l.lit(want))},
                              .goal = l.eq(x, l.lit(want + 1))};
                const auto r = cvc5->check(q, {});
                if (r.verdict != Verdict::Invalid || !r.model || r.model->at("x").number != want) {
                    wrong.fetch_add(1);
                }
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    CHECK(wrong.load() == 0);
}
