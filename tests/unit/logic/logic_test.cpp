// Unit tests for the logic IR (KEEL-030): builders and their trivial simplifications, hash-consing,
// sort rules, the SMT-LIB printer, normalization and the evaluator.
#include "keel/logic.h"

#include <doctest/doctest.h>

#include <limits>
#include <string>

using keel::logic::Binder;
using keel::logic::Int128;
using keel::logic::Logic;
using keel::logic::Op;
using keel::logic::Query;
using keel::logic::Sort;
using keel::logic::Term;
using keel::logic::Value;

TEST_CASE("hash-consing: equal terms are one node") {
    Logic l;
    const Term x = l.var("x", Sort::Int);
    CHECK(l.add({x, l.lit(1)}) == l.add({x, l.lit(1)}));
    CHECK(l.add({x, l.lit(1)}) != l.add({l.lit(1), x})); // order matters until normalization
    CHECK(l.var("x", Sort::Int) == x);
    CHECK(l.var("x", Sort::Bool) != x); // a different sort is a different variable
}

TEST_CASE("builders simplify only trivial cases") {
    Logic l;
    const Term p = l.var("p", Sort::Bool);
    const Term x = l.var("x", Sort::Int);
    CHECK(l.all({l.truth(true), p}) == p);
    CHECK(l.all({p, l.truth(false)}) == l.truth(false));
    CHECK(l.all({}) == l.truth(true));
    CHECK(l.any({l.truth(false), p}) == p);
    CHECK(l.any({p, l.truth(true)}) == l.truth(true));
    CHECK(l.negate(l.negate(p)) == p);
    CHECK(l.implies(l.truth(true), p) == p);
    CHECK(l.implies(p, l.truth(true)) == l.truth(true));
    CHECK(l.implies(l.truth(false), p) == l.truth(true));
    CHECK(l.eq(x, x) == l.truth(true));
    CHECK(l.eq(l.lit(2), l.lit(3)) == l.truth(false));
    CHECK(l.le(l.lit(2), l.lit(3)) == l.truth(true));
    CHECK(l.lt(x, x) == l.truth(false));
    CHECK(l.lt(l.lit(2), l.lit(2)) == l.truth(false));
    CHECK(l.lt(l.lit(1), l.lit(2)) == l.truth(true));
    CHECK(l.ite(l.truth(true), x, l.lit(0)) == x);
    CHECK(l.neg(l.lit(5)) == l.lit(-5));
    CHECK(l.forall({}, p) == p);
    // Nothing deeper: x + 0 stays, x <= x + 1 stays.
    CHECK(l.add({x, l.lit(0)})->op == Op::Add);
    CHECK(l.le(x, l.add({x, l.lit(1)}))->op == Op::Le);
}

TEST_CASE("the SMT-LIB printer") {
    Logic l;
    const Term x = l.var("x", Sort::Int);
    const Term y = l.var("y@1", Sort::Int);
    CHECK(keel::logic::to_smtlib(l.le(l.lit(-3), l.add({x, y}))) == "(<= (- 3) (+ x y@1))");
    CHECK(keel::logic::to_smtlib(l.var("a b", Sort::Int)) == "|a b|");
    CHECK(keel::logic::to_smtlib(l.var("0x", Sort::Int)) == "|0x|");
    const Term big = l.lit(static_cast<Int128>(1) << 64);
    CHECK(keel::logic::to_smtlib(big) == "18446744073709551616");
    const Term q = l.forall({Binder{"i", Sort::Int}},
                            l.le(l.lit(0), l.app("f", {l.var("i", Sort::Int)}, Sort::Int)),
                            {l.app("f", {l.var("i", Sort::Int)}, Sort::Int)});
    CHECK(keel::logic::to_smtlib(q) == "(forall ((i Int)) (! (<= 0 (f i)) :pattern ((f i))))");
    const Query query{.assumptions = {l.le(l.lit(0), x)}, .goal = l.lt(x, l.add({x, l.lit(1)}))};
    CHECK(keel::logic::to_smtlib(query) == "(set-logic ALL)\n"
                                           "(declare-fun x () Int)\n"
                                           "(assert (<= 0 x))\n"
                                           "(assert (not (< x (+ x 1))))\n"
                                           "(check-sat)\n");
    const Query with_fn{.goal = l.eq(l.app("len", {x}, Sort::Int), l.lit(0))};
    CHECK(keel::logic::to_smtlib(with_fn).find("(declare-fun len (Int) Int)\n") !=
          std::string::npos);
}

TEST_CASE("a quantifier keeps only a trigger that can be a pattern (BUG-0064)") {
    Logic l;
    const Term i = l.var("i", Sort::Int);
    const Term c = l.var("c", Sort::Bool);
    const Term body = l.le(l.lit(0), l.app("f", {i}, Sort::Int));
    const Term good = l.app("f", {i}, Sort::Int);
    // a trigger with an `if` in it, as substituting `n / 10` into `f(n)` makes one
    const Term bad = l.app("f", {l.ite(c, i, l.neg(i))}, Sort::Int);
    const Term kept = l.forall({Binder{"i", Sort::Int}}, body, {good});
    REQUIRE(kept->kids.size() == 2);
    CHECK(kept->kids[1] == good);
    const Term dropped = l.forall({Binder{"i", Sort::Int}}, body, {bad});
    CHECK(dropped->kids.size() == 1); // the solver chooses
    CHECK(keel::logic::to_smtlib(dropped).find(":pattern") == std::string::npos);
    const Term multi = l.exists({Binder{"i", Sort::Int}}, body, {good, bad});
    CHECK(multi->kids.size() == 1); // a multi-pattern is one: all of it or none
    keel::logic::Node raw;
    raw.op = keel::logic::Op::Forall;
    raw.binders = {Binder{"i", Sort::Int}};
    raw.kids = {body, l.eq(i, l.lit(0))}; // logic in a trigger, built directly
    CHECK(l.make(raw)->kids.size() == 1);
}

TEST_CASE("well_formed finds names used two ways") {
    Logic l;
    const Query ok{.goal = l.le(l.var("x", Sort::Int), l.lit(1))};
    CHECK(keel::logic::well_formed(ok).empty());
    const Query two_sorts{.assumptions = {l.var("x", Sort::Bool)},
                          .goal = l.le(l.var("x", Sort::Int), l.lit(1))};
    CHECK(keel::logic::well_formed(two_sorts) ==
          std::vector<std::string>{"`x` is used as both Bool and Int"});
    const Query two_sigs{.goal = l.eq(l.app("f", {l.lit(1)}, Sort::Int),
                                      l.app("f", {l.lit(1), l.lit(2)}, Sort::Int))};
    CHECK(keel::logic::well_formed(two_sigs) ==
          std::vector<std::string>{"function `f` is used with two signatures"});
    const Query bound_ok{.goal =
                             l.all({l.var("i", Sort::Bool),
                                    l.forall({Binder{"i", Sort::Int}},
                                             l.le(l.var("i", Sort::Int), l.var("i", Sort::Int)))})};
    CHECK(keel::logic::well_formed(bound_ok).empty()); // a bound i is not the free one
    CHECK(keel::logic::well_formed(Query{}) == std::vector<std::string>{"the query has no goal"});
}

TEST_CASE("normalize: names by first occurrence, commutative operands sorted, and/or flattened") {
    Logic l;
    const Term a = l.var("alpha", Sort::Int);
    const Term b = l.var("beta", Sort::Int);
    const Term p = l.var("p", Sort::Bool);
    std::map<std::string, std::string> renaming;
    const Query q{.goal = l.all({l.all({p, l.le(a, b)}), p})};
    const Query n = keel::logic::normalize(l, q, &renaming);
    CHECK(keel::logic::to_smtlib(n.goal) == "(and (<= v0 v1) v2)"); // flattened, deduplicated
    CHECK(renaming ==
          std::map<std::string, std::string>{{"alpha", "v0"}, {"beta", "v1"}, {"p", "v2"}});
    // Bound variables by position.
    const Query fq{.goal = l.forall({Binder{"k", Sort::Int}}, l.le(l.var("k", Sort::Int), a))};
    CHECK(keel::logic::to_smtlib(keel::logic::normalize(l, fq).goal) ==
          "(forall ((b0 Int)) (<= b0 v0))");
    // x + 1 and 1 + x are one normal form.
    const Query s1{.goal = l.eq(l.add({a, l.lit(1)}), b)};
    const Query s2{.goal = l.eq(b, l.add({l.lit(1), a}))};
    CHECK(keel::logic::normalize(l, s1).goal == keel::logic::normalize(l, s2).goal);
}

TEST_CASE("evaluate: Euclidean div and mod, unknowns, and quantifiers over a domain") {
    Logic l;
    const auto num = [](Int128 i) { return Value{.sort = Sort::Int, .number = i}; };
    const auto val = [&](Term t, const keel::logic::Assignment& a = {},
                         const keel::logic::EvalOptions& o = {}) {
        return keel::logic::evaluate(t, a, o);
    };
    CHECK(val(l.div(l.lit(-7), l.lit(2))) == num(-4)); // SMT-LIB: -7 = 2 * -4 + 1
    CHECK(val(l.mod(l.lit(-7), l.lit(2))) == num(1));
    CHECK(val(l.div(l.lit(7), l.lit(-2))) == num(-3)); // 7 = -2 * -3 + 1
    CHECK(val(l.mod(l.lit(7), l.lit(-2))) == num(1));
    CHECK(!val(l.div(l.lit(1), l.lit(0)))); // the model's choice, not ours
    CHECK(!val(l.var("x", Sort::Int)));     // no value given
    const Int128 max = std::numeric_limits<Int128>::max();
    CHECK(!val(l.add({l.lit(max), l.lit(1)}))); // beyond 128 bits: no value
    CHECK(val(l.add({l.var("x", Sort::Int), l.lit(2)}), {{"x", num(3)}}) == num(5));
    const Term all =
        l.forall({Binder{"i", Sort::Int}},
                 l.le(l.mul({l.var("i", Sort::Int), l.var("i", Sort::Int)}), l.lit(9)));
    CHECK(!val(all));
    CHECK(val(all, {}, {.domain = std::pair<Int128, Int128>{-3, 3}})->truth);
    CHECK(!val(all, {}, {.domain = std::pair<Int128, Int128>{-4, 3}})->truth);
    CHECK(!val(all, {}, {.domain = std::pair<Int128, Int128>{-3, 4}})->truth); // only 4 fails
    // A short circuit decides even when the other side has no value.
    CHECK(val(l.any({l.var("p", Sort::Bool), l.eq(l.lit(1), l.var("y", Sort::Int))}),
              {{"p", Value{.sort = Sort::Bool, .truth = true}}})
              ->truth);
}

TEST_CASE("to_keel: infix with only the parentheses precedence needs") {
    keel::logic::Logic l;
    using keel::logic::Sort;
    using keel::logic::to_keel;
    const auto x = l.var("x", Sort::Int);
    const auto y = l.var("y@2", Sort::Int);
    const auto p = l.var("p", Sort::Bool);
    const auto q = l.var("q", Sort::Bool);
    CHECK(to_keel(l.le(l.add({x, y}), l.lit(9))) == "x + y@2 <= 9");
    CHECK(to_keel(l.mul({l.add({x, l.lit(1)}), y})) == "(x + 1) * y@2");
    CHECK(to_keel(l.sub(x, l.sub(y, l.lit(1)))) == "x - (y@2 - 1)");
    CHECK(to_keel(l.sub(l.sub(x, y), l.lit(1))) == "x - y@2 - 1");
    CHECK(to_keel(l.any({l.all({p, q}), l.negate(p)})) == "p && q || !p");
    CHECK(to_keel(l.all({l.any({p, q}), q})) == "(p || q) && q");
    CHECK(to_keel(l.implies(p, l.implies(q, p))) == "p ==> (q ==> p)");
    CHECK(to_keel(l.eq(l.lt(x, y), p)) == "(x < y@2) == p");
    CHECK(to_keel(l.neg(l.add({x, y}))) == "-(x + y@2)");
    CHECK(to_keel(l.div(x, l.lit(2))) == "x div 2"); // Euclidean: not Keel's `/`
    CHECK(to_keel(l.ite(p, x, y)) == "if p { x } else { y@2 }");
}

TEST_CASE("to_keel: the VC generator's shapes read as Keel: a[i], a.len, a / b, abs") {
    keel::logic::Logic l;
    using keel::logic::Sort;
    using keel::logic::to_keel;
    const auto a = l.var("a@1", Sort::Int);
    const auto i = l.var("i", Sort::Int);
    CHECK(to_keel(l.app("%at", {a, i}, Sort::Int)) == "a@1[i]");
    CHECK(to_keel(l.app("%atb", {a, l.add({i, l.lit(1)})}, Sort::Bool)) == "a@1[i + 1]");
    CHECK(to_keel(l.app("%len", {a}, Sort::Int)) == "a@1.len");
    CHECK(to_keel(l.app("f", {a, i}, Sort::Int)) == "f(a@1, i)");
    // Keel's truncating division, as vc.cpp's trunc_div builds it
    const auto abs = [&](keel::logic::Term v) { return l.ite(l.le(l.lit(0), v), v, l.neg(v)); };
    const auto trunc = [&](keel::logic::Term u, keel::logic::Term v) {
        const auto qq = l.div(abs(u), abs(v));
        return l.ite(l.iff(l.le(l.lit(0), u), l.lt(l.lit(0), v)), qq, l.neg(qq));
    };
    const auto n = l.var("n", Sort::Int);
    CHECK(to_keel(trunc(l.mul({n, l.add({n, l.lit(1)})}), l.lit(2))) == "n * (n + 1) / 2");
    CHECK(to_keel(trunc(a, i)) == "a@1 / i");
    CHECK(to_keel(l.add({trunc(a, i), l.lit(1)})) == "a@1 / i + 1");
    CHECK(to_keel(abs(i)) == "abs(i)");
    CHECK(to_keel(l.forall({{"j", Sort::Int}},
                           l.le(l.lit(0), l.app("%at", {a, l.var("j", Sort::Int)}, Sort::Int)))) ==
          "forall j: 0 <= a@1[j]");
}

TEST_CASE("bit-vectors (KEEL-088): literals, folding, SMT-LIB, well-formedness, normal form") {
    keel::logic::Logic l;
    // a literal is its value modulo 2^width; a function of literals is folded
    CHECK(l.bv_lit(-1, 8)->value == 255);
    CHECK(l.bv("bvadd", {l.bv_lit(200, 8), l.bv_lit(100, 8)}) == l.bv_lit(44, 8));
    CHECK(l.bv("bvsdiv", {l.bv_lit(-7, 8), l.bv_lit(2, 8)}) == l.bv_lit(-3, 8)); // truncates
    CHECK(l.bv("bvslt", {l.bv_lit(-1, 8), l.bv_lit(0, 8)}) == l.truth(true));
    CHECK(l.bv("bvult", {l.bv_lit(-1, 8), l.bv_lit(0, 8)}) == l.truth(false));
    CHECK(l.bv_extend(l.bv_lit(-2, 8), 16, true) == l.bv_lit(0xFFFE, 16));
    CHECK(l.bv_extend(l.bv_lit(-2, 8), 16, false) == l.bv_lit(0xFE, 16));
    CHECK(l.bv_extract(l.bv_lit(0x1234, 16), 11, 4) == l.bv_lit(0x23, 8));
    // extending to its own width, or taking all of it, is the term itself
    const Term x = l.bv_var("x", 32);
    CHECK(l.bv_extend(x, 32, false) == x);
    CHECK(l.bv_extract(x, 31, 0) == x);
    // SMT-LIB
    const Term t = l.bv("bvand", {l.bv_extend(l.bv_var("b", 8), 32, true), x});
    CHECK(keel::logic::to_smtlib(t) == "(bvand ((_ sign_extend 24) b) x)");
    CHECK(keel::logic::to_smtlib(l.bv_lit(5, 4)) == "(_ bv5 4)");
    keel::logic::Query q;
    q.goal = l.bv("bvule", {t, x});
    CHECK(keel::logic::to_smtlib(q) ==
          "(set-logic ALL)\n(declare-fun b () (_ BitVec 8))\n(declare-fun x () (_ BitVec 32))\n"
          "(assert (not (bvule (bvand ((_ sign_extend 24) b) x) x)))\n(check-sat)\n");
    CHECK(keel::logic::well_formed(q).empty());
    // a name at two widths, and a function of bit-vectors, are not well formed
    keel::logic::Query two;
    two.goal = l.eq(l.bv_extend(l.bv_var("x", 8), 32, false), x);
    CHECK(keel::logic::well_formed(two) ==
          std::vector<std::string>{"`x` is used as two sorts of bit-vector or number"});
    keel::logic::Query fn;
    fn.goal = l.eq(l.app("f", {x}, keel::logic::Sort::Int), l.lit(0));
    CHECK(keel::logic::well_formed(fn) ==
          std::vector<std::string>{"function `f` takes or gives a bit-vector"});
    // the normal form renames a bit-vector keeping its width
    // ...and its declaration, so two queries that differ only in widths never share a cache key
    const keel::logic::Query n = keel::logic::normalize(l, q);
    CHECK(keel::logic::to_smtlib(n) ==
          "(set-logic ALL)\n(declare-fun v0 () (_ BitVec 8))\n(declare-fun v1 () (_ BitVec 32))\n"
          "(assert (not (bvule (bvand ((_ sign_extend 24) v0) v1) v1)))\n(check-sat)\n");
    CHECK(keel::logic::to_keel(t) == "(b & x)");
}
