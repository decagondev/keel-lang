// The ISolver conformance suite (KEEL-031, docs/architecture/08-proof-engine.md section 8): logic
// queries with known verdicts. Every ISolver must give each one its verdict, and an Invalid
// verdict must come with a model the evaluator confirms (when the query can be evaluated). This
// is what substitutability (Liskov) means for solvers: any of them can replace any other.
#pragma once

#include "keel/logic.h"
#include "keel/smt.h"

#include <functional>
#include <string>
#include <vector>

namespace smt_conformance {

using keel::logic::Binder;
using keel::logic::Logic;
using keel::logic::Query;
using keel::logic::Sort;
using keel::logic::Term;
using keel::smt::Verdict;

struct Case {
    std::string name;
    std::function<Query(Logic&)> build;
    Verdict expected;
};

// Shorthand for building cases.
struct B {
    Logic& l;
    Term x() const { return l.var("x", Sort::Int); }
    Term y() const { return l.var("y", Sort::Int); }
    Term z() const { return l.var("z", Sort::Int); }
    Term p() const { return l.var("p", Sort::Bool); }
    Term q() const { return l.var("q", Sort::Bool); }
    Term n(keel::logic::Int128 v) const { return l.lit(v); }
    Term i() const { return l.var("i", Sort::Int); }
    Term f(Term a) const { return l.app("f", {a}, Sort::Int); }
    Term range(Term v, keel::logic::Int128 lo, keel::logic::Int128 hi) const {
        return l.all({l.le(l.lit(lo), v), l.le(v, l.lit(hi))});
    }
};

inline Query goal(Term g) {
    return Query{.assumptions = {}, .goal = g};
}
inline Query given(std::vector<Term> as, Term g) {
    return Query{.assumptions = std::move(as), .goal = g};
}

inline std::vector<Case> cases() {
    using V = Verdict;
    std::vector<Case> c;
    const auto add = [&c](std::string name, V v, std::function<Query(B)> f) {
        c.push_back({std::move(name), [f](Logic& l) { return f(B{l}); }, v});
    };
    static constexpr keel::logic::Int128 kU64Max = (static_cast<keel::logic::Int128>(1) << 64) - 1;

    // ---- Propositional
    add("true", V::Valid, [](B b) { return goal(b.l.truth(true)); });
    add("false", V::Invalid, [](B b) { return goal(b.l.truth(false)); });
    add("excluded middle", V::Valid, [](B b) { return goal(b.l.any({b.p(), b.l.negate(b.p())})); });
    add("a variable alone", V::Invalid, [](B b) { return goal(b.p()); });
    add("modus ponens", V::Valid,
        [](B b) { return given({b.p(), b.l.implies(b.p(), b.q())}, b.q()); });
    add("affirming the consequent", V::Invalid,
        [](B b) { return given({b.q(), b.l.implies(b.p(), b.q())}, b.p()); });
    add("de Morgan", V::Valid, [](B b) {
        return goal(b.l.iff(b.l.negate(b.l.all({b.p(), b.q()})),
                            b.l.any({b.l.negate(b.p()), b.l.negate(b.q())})));
    });
    add("iff is not implies", V::Invalid,
        [](B b) { return goal(b.l.iff(b.p(), b.l.implies(b.p(), b.q()))); });
    add("ite on a bool", V::Valid,
        [](B b) { return goal(b.l.eq(b.l.ite(b.p(), b.x(), b.x()), b.x())); });
    add("contradictory assumptions prove anything", V::Valid,
        [](B b) { return given({b.p(), b.l.negate(b.p())}, b.l.truth(false)); });
    add("distinct bools", V::Valid, [](B b) {
        return goal(b.l.negate(b.l.distinct({b.p(), b.q(), b.l.var("r", Sort::Bool)})));
    });

    // ---- Linear integer arithmetic
    add("x < x + 1", V::Valid, [](B b) { return goal(b.l.lt(b.x(), b.l.add({b.x(), b.n(1)}))); });
    add("x <= x - 1", V::Invalid, [](B b) { return goal(b.l.le(b.x(), b.l.sub(b.x(), b.n(1)))); });
    add("transitivity", V::Valid, [](B b) {
        return given({b.l.lt(b.x(), b.y()), b.l.lt(b.y(), b.z())}, b.l.lt(b.x(), b.z()));
    });
    add("no transitivity of distinctness", V::Invalid, [](B b) {
        return given({b.l.distinct({b.x(), b.y()}), b.l.distinct({b.y(), b.z()})},
                     b.l.distinct({b.x(), b.z()}));
    });
    add("integers are discrete", V::Valid, [](B b) {
        return given({b.l.lt(b.n(2), b.x()), b.l.lt(b.x(), b.n(4))}, b.l.eq(b.x(), b.n(3)));
    });
    add("2x = 1 has no integer solution", V::Valid,
        [](B b) { return goal(b.l.distinct({b.l.mul({b.n(2), b.x()}), b.n(1)})); });
    add("x + y = y + x", V::Valid,
        [](B b) { return goal(b.l.eq(b.l.add({b.x(), b.y()}), b.l.add({b.y(), b.x()}))); });
    add("x - y = y - x", V::Invalid,
        [](B b) { return goal(b.l.eq(b.l.sub(b.x(), b.y()), b.l.sub(b.y(), b.x()))); });
    add("negation", V::Valid,
        [](B b) { return goal(b.l.eq(b.l.add({b.x(), b.l.neg(b.x())}), b.n(0))); });
    add("a positive is not negative", V::Valid,
        [](B b) { return given({b.l.lt(b.n(0), b.x())}, b.l.negate(b.l.lt(b.x(), b.n(0)))); });
    add("x is not always positive", V::Invalid, [](B b) { return goal(b.l.lt(b.n(0), b.x())); });
    add("large literals", V::Valid,
        [](B b) { return goal(b.l.lt(b.n(kU64Max), b.l.add({b.n(kU64Max), b.n(1)}))); });
    add("2^64 is not a u64", V::Valid,
        [](B b) { return goal(b.l.negate(b.range(b.n(kU64Max + 1), 0, kU64Max))); });
    add("ite picks a branch", V::Valid, [](B b) {
        const Term m = b.l.ite(b.l.le(b.x(), b.y()), b.y(), b.x());
        return goal(b.l.all({b.l.le(b.x(), m), b.l.le(b.y(), m)}));
    });
    add("max is not min", V::Invalid, [](B b) {
        const Term m = b.l.ite(b.l.le(b.x(), b.y()), b.y(), b.x());
        return goal(b.l.le(m, b.x()));
    });

    // ---- Keel-shaped: range facts of fixed-width integers
    add("u8 + u8 fits u16", V::Valid, [](B b) {
        return given({b.range(b.x(), 0, 255), b.range(b.y(), 0, 255)},
                     b.range(b.l.add({b.x(), b.y()}), 0, 65535));
    });
    add("u8 + u8 can overflow u8", V::Invalid, [](B b) {
        return given({b.range(b.x(), 0, 255), b.range(b.y(), 0, 255)},
                     b.range(b.l.add({b.x(), b.y()}), 0, 255));
    });
    add("a guarded increment fits", V::Valid, [](B b) {
        return given({b.range(b.x(), 0, 255), b.l.lt(b.x(), b.n(255))},
                     b.range(b.l.add({b.x(), b.n(1)}), 0, 255));
    });
    add("u64 max + 1 overflows", V::Invalid, [](B b) {
        return given({b.range(b.x(), 0, kU64Max)}, b.range(b.l.add({b.x(), b.n(1)}), 0, kU64Max));
    });
    add("i8 negation overflows at -128", V::Invalid,
        [](B b) { return given({b.range(b.x(), -128, 127)}, b.range(b.l.neg(b.x()), -128, 127)); });
    add("wrapping add is mod 256", V::Valid, [](B b) {
        const Term w = b.l.mod(b.l.add({b.x(), b.y()}), b.n(256));
        return given({b.range(b.x(), 0, 255), b.range(b.y(), 0, 255)}, b.range(w, 0, 255));
    });

    // ---- div and mod (SMT-LIB: Euclidean)
    add("mod is never negative", V::Valid, [](B b) {
        return given({b.l.distinct({b.y(), b.n(0)})}, b.l.le(b.n(0), b.l.mod(b.x(), b.y())));
    });
    add("-7 div 2 is -4", V::Valid,
        [](B b) { return goal(b.l.eq(b.l.div(b.n(-7), b.n(2)), b.n(-4))); });
    add("-7 mod 2 is 1", V::Valid,
        [](B b) { return goal(b.l.eq(b.l.mod(b.n(-7), b.n(2)), b.n(1))); });
    add("7 div -2 is -3", V::Valid,
        [](B b) { return goal(b.l.eq(b.l.div(b.n(7), b.n(-2)), b.n(-3))); });
    add("division identity", V::Valid, [](B b) {
        const Term d = b.l.mul({b.y(), b.l.div(b.x(), b.y())});
        return given({b.l.distinct({b.y(), b.n(0)})},
                     b.l.eq(b.l.add({d, b.l.mod(b.x(), b.y())}), b.x()));
    });
    add("x div 2 <= x for natural x", V::Valid,
        [](B b) { return given({b.l.le(b.n(0), b.x())}, b.l.le(b.l.div(b.x(), b.n(2)), b.x())); });
    add("x div 2 <= x is false for negative x", V::Invalid,
        [](B b) { return goal(b.l.le(b.l.div(b.x(), b.n(2)), b.x())); });
    add("x mod 2 is 0 or 1", V::Valid, [](B b) {
        const Term m = b.l.mod(b.x(), b.n(2));
        return goal(b.l.any({b.l.eq(m, b.n(0)), b.l.eq(m, b.n(1))}));
    });

    // ---- Nonlinear (easy)
    add("squares are not negative", V::Valid,
        [](B b) { return goal(b.l.le(b.n(0), b.l.mul({b.x(), b.x()}))); });
    add("x * x = 2 has no integer solution", V::Valid,
        [](B b) { return goal(b.l.distinct({b.l.mul({b.x(), b.x()}), b.n(2)})); });
    add("x * y = 6 has a solution", V::Invalid,
        [](B b) { return goal(b.l.distinct({b.l.mul({b.x(), b.y()}), b.n(6)})); });
    add("products of u8s fit u16", V::Valid, [](B b) {
        return given({b.range(b.x(), 0, 255), b.range(b.y(), 0, 255)},
                     b.l.le(b.l.mul({b.x(), b.y()}), b.n(65025)));
    });

    // ---- Uninterpreted functions
    add("congruence", V::Valid,
        [](B b) { return given({b.l.eq(b.x(), b.y())}, b.l.eq(b.f(b.x()), b.f(b.y()))); });
    add("no injectivity", V::Invalid,
        [](B b) { return given({b.l.eq(b.f(b.x()), b.f(b.y()))}, b.l.eq(b.x(), b.y())); });
    add("a function is unconstrained", V::Invalid,
        [](B b) { return goal(b.l.eq(b.f(b.n(0)), b.n(0))); });
    add("two-argument congruence", V::Valid, [](B b) {
        const auto g = [&](Term u, Term v) { return b.l.app("g", {u, v}, Sort::Bool); };
        return given({b.l.eq(b.x(), b.y()), g(b.x(), b.z())}, g(b.y(), b.z()));
    });

    // ---- Quantifiers
    add("instantiate a forall", V::Valid, [](B b) {
        const Term all = b.l.forall({Binder{"i", Sort::Int}}, b.l.le(b.n(0), b.f(b.i())));
        return given({all}, b.l.le(b.n(0), b.f(b.l.add({b.x(), b.n(1)}))));
    });
    add("a forall does not hold for one point", V::Invalid, [](B b) {
        return given({b.l.le(b.n(0), b.f(b.n(3)))},
                     b.l.forall({Binder{"i", Sort::Int}}, b.l.le(b.n(0), b.f(b.i()))));
    });
    add("exists a witness", V::Valid,
        [](B b) { return goal(b.l.exists({Binder{"i", Sort::Int}}, b.l.lt(b.x(), b.i()))); });
    add("no greatest integer", V::Valid, [](B b) {
        return goal(b.l.negate(b.l.exists(
            {Binder{"i", Sort::Int}},
            b.l.forall({Binder{"j", Sort::Int}}, b.l.le(b.l.var("j", Sort::Int), b.i())))));
    });
    add("a bounded forall", V::Valid, [](B b) {
        const Term body = b.l.implies(b.range(b.i(), 0, 9), b.l.lt(b.i(), b.n(10)));
        return goal(b.l.forall({Binder{"i", Sort::Int}}, body));
    });
    add("a bounded forall that fails at its end", V::Invalid, [](B b) {
        const Term body = b.l.implies(b.range(b.i(), 0, 10), b.l.lt(b.i(), b.n(10)));
        return goal(b.l.forall({Binder{"i", Sort::Int}}, body));
    });
    add("a binder named like a free variable is not it", V::Invalid, [](B b) {
        // forall x. x = x is true, but the free x below is a different variable
        const Term all = b.l.forall({Binder{"x", Sort::Int}}, b.l.eq(b.x(), b.x()));
        return goal(b.l.all({all, b.l.eq(b.x(), b.n(5))}));
    });
    add("a trigger does not change the meaning", V::Valid, [](B b) {
        const Term all =
            b.l.forall({Binder{"i", Sort::Int}}, b.l.eq(b.f(b.i()), b.i()), {b.f(b.i())});
        return given({all}, b.l.eq(b.f(b.n(7)), b.n(7)));
    });

    // ---- Names the printer has to quote
    add("names with spaces and digits", V::Valid, [](B b) {
        const Term v = b.l.var("a b", Sort::Int);
        const Term w = b.l.var("0x", Sort::Int);
        return given({b.l.eq(v, w)}, b.l.eq(w, v));
    });
    add("names with @ and % (lowering's temporaries)", V::Invalid,
        [](B b) { return goal(b.l.eq(b.l.var("x@1", Sort::Int), b.l.var("%t#3", Sort::Int))); });
    return c;
}

} // namespace smt_conformance
