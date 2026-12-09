// A RapidCheck generator of logic IR queries (KEEL-030). It makes term *shapes* whose variables are
// indices, not names, so one shape can be built under different names: alpha-equivalent queries
// for LOGIC-002, and the same query twice for LOGIC-001 and LOGIC-003.
//   free Int variables 0..2, free Bool variables 3..4, a unary function f : Int -> Int,
//   quantifiers binding one or two Int variables, referred to by binding level.
#pragma once

#include "keel/logic.h"

#include <rapidcheck.h>

#include <array>
#include <string>
#include <vector>

namespace logic_gen {

using keel::logic::Int128;
using keel::logic::Logic;
using keel::logic::Op;
using keel::logic::Sort;
using keel::logic::Term;

struct Shape {
    Op op = Op::True;
    Int128 value = 0;
    int free = -1;   // Var: a free variable index
    int bound = -1;  // Var: a binding level (0 = outermost binder in scope)
    int binders = 0; // Forall/Exists: how many Int binders it adds
    std::vector<Shape> kids;
};

inline rc::Gen<Shape> int_shape(int depth, int levels, bool full = true);
inline rc::Gen<Shape> bool_shape(int depth, int levels, bool full = true);

inline Shape node(Op op, std::vector<Shape> kids) {
    Shape s;
    s.op = op;
    s.kids = std::move(kids);
    return s;
}

inline rc::Gen<Shape> int_leaf(int levels) {
    std::vector<rc::Gen<Shape>> gens{rc::gen::map(rc::gen::inRange(-5, 6),
                                                  [](int v) {
                                                      Shape s;
                                                      s.op = Op::Lit;
                                                      s.value = v;
                                                      return s;
                                                  }),
                                     rc::gen::map(rc::gen::inRange(0, 3), [](int i) {
                                         Shape s;
                                         s.op = Op::Var;
                                         s.free = i;
                                         return s;
                                     })};
    if (levels > 0) {
        gens.push_back(rc::gen::map(rc::gen::inRange(0, levels), [](int b) {
            Shape s;
            s.op = Op::Var;
            s.bound = b;
            return s;
        }));
    }
    return rc::gen::join(rc::gen::elementOf(gens));
}

inline rc::Gen<Shape> int_shape(int depth, int levels, bool full) {
    if (depth <= 0) {
        return int_leaf(levels);
    }
    const auto sub = [depth, levels, full] { return int_shape(depth - 1, levels, full); };
    const auto two = [sub](Op op) {
        return rc::gen::map(rc::gen::tuple(rc::gen::lazy(sub), rc::gen::lazy(sub)),
                            [op](const std::tuple<Shape, Shape>& t) {
                                return node(op, {std::get<0>(t), std::get<1>(t)});
                            });
    };
    const auto one = [sub](Op op) {
        return rc::gen::map(rc::gen::lazy(sub), [op](const Shape& x) { return node(op, {x}); });
    };
    const auto ite =
        rc::gen::map(rc::gen::tuple(rc::gen::lazy([depth, levels, full] {
                                        return bool_shape(depth - 1, levels, full);
                                    }),
                                    rc::gen::lazy(sub), rc::gen::lazy(sub)),
                     [](const std::tuple<Shape, Shape, Shape>& t) {
                         return node(Op::Ite, {std::get<0>(t), std::get<1>(t), std::get<2>(t)});
                     });
    return rc::gen::weightedOneOf<Shape>({{3, int_leaf(levels)},
                                          {2, two(Op::Add)},
                                          {1, two(Op::Sub)},
                                          {1, two(Op::Mul)},
                                          {1, one(Op::Neg)},
                                          {1, two(Op::Div)},
                                          {1, two(Op::Mod)},
                                          {full ? 1U : 0U, one(Op::App)},
                                          {1, ite}});
}

inline rc::Gen<Shape> bool_shape(int depth, int levels, bool full) {
    const auto leaf =
        rc::gen::oneOf(rc::gen::just(node(Op::True, {})), rc::gen::just(node(Op::False, {})),
                       rc::gen::map(rc::gen::inRange(3, 5), [](int i) {
                           Shape s;
                           s.op = Op::Var;
                           s.free = i;
                           return s;
                       }));
    if (depth <= 0) {
        return leaf;
    }
    const auto b = [depth, levels, full] { return bool_shape(depth - 1, levels, full); };
    const auto i = [depth, levels, full] { return int_shape(depth - 1, levels, full); };
    const auto pair = [](auto ga, auto gb, Op op) {
        return rc::gen::map(rc::gen::tuple(rc::gen::lazy(ga), rc::gen::lazy(gb)),
                            [op](const std::tuple<Shape, Shape>& t) {
                                return node(op, {std::get<0>(t), std::get<1>(t)});
                            });
    };
    const auto quant = [depth, levels, full](Op op) {
        return rc::gen::mapcat(rc::gen::inRange(1, 3), [depth, levels, full, op](int n) {
            return rc::gen::map(bool_shape(depth - 1, levels + n, full),
                                [op, n](const Shape& body) {
                                    Shape s = node(op, {body});
                                    s.binders = n;
                                    return s;
                                });
        });
    };
    const auto many = [b](Op op) {
        return rc::gen::mapcat(rc::gen::inRange<std::size_t>(2, 4), [b, op](std::size_t n) {
            return rc::gen::map(rc::gen::container<std::vector<Shape>>(n, rc::gen::lazy(b)),
                                [op](const std::vector<Shape>& ks) { return node(op, ks); });
        });
    };
    return rc::gen::weightedOneOf<Shape>(
        {{2, leaf},
         {2, many(Op::And)},
         {2, many(Op::Or)},
         {1, rc::gen::map(rc::gen::lazy(b), [](const Shape& x) { return node(Op::Not, {x}); })},
         {1, pair(b, b, Op::Implies)},
         {1, pair(b, b, Op::Iff)},
         {2, pair(i, i, Op::Eq)},
         {2, pair(i, i, Op::Lt)},
         {2, pair(i, i, Op::Le)},
         {1, pair(i, i, Op::Distinct)},
         {full ? 1U : 0U, quant(Op::Forall)},
         {full ? 1U : 0U, quant(Op::Exists)}});
}

struct QueryShape {
    std::vector<Shape> assumptions;
    Shape goal;
};

// full: with quantifiers and f. Without them every query can be evaluated exactly (SMT-001).
inline rc::Gen<QueryShape> query_shape(bool full = true) {
    const auto assumptions =
        rc::gen::mapcat(rc::gen::inRange<std::size_t>(0, 3), [full](std::size_t n) {
            return rc::gen::container<std::vector<Shape>>(n, bool_shape(2, 0, full));
        });
    return rc::gen::map(rc::gen::tuple(assumptions, bool_shape(4, 0, full)),
                        [](const std::tuple<std::vector<Shape>, Shape>& t) {
                            return QueryShape{std::get<0>(t), std::get<1>(t)};
                        });
}

// The names a shape is built under: five free names, and one name per binding level.
struct Names {
    std::array<std::string, 5> free;
    std::string bound_prefix;
};
inline const Names kNamesA{{"x", "y", "z", "p", "q"}, "i"};
inline const Names kNamesB{{"apple", "pear", "fig", "flag", "bit"}, "k"};

// NOLINTNEXTLINE(misc-no-recursion)
inline Term build(Logic& l, const Shape& s, const Names& n, int levels = 0) {
    std::vector<Term> ks;
    const int inner = levels + s.binders;
    for (const Shape& k : s.kids) {
        ks.push_back(build(l, k, n, inner));
    }
    switch (s.op) {
    case Op::True:
        return l.truth(true);
    case Op::False:
        return l.truth(false);
    case Op::Lit:
        return l.lit(s.value);
    case Op::BvApp: // shapes are of Int and Bool terms; bit-vectors have laws of their own
        return l.truth(true);
    case Op::Var:
        if (s.free >= 0) {
            return l.var(n.free.at(static_cast<std::size_t>(s.free)),
                         s.free < 3 ? Sort::Int : Sort::Bool);
        }
        return l.var(n.bound_prefix + std::to_string(s.bound), Sort::Int);
    case Op::App:
        return l.app("f", ks, Sort::Int);
    case Op::Not:
        return l.negate(ks[0]);
    case Op::And:
        return l.all(ks);
    case Op::Or:
        return l.any(ks);
    case Op::Implies:
        return l.implies(ks[0], ks[1]);
    case Op::Iff:
        return l.iff(ks[0], ks[1]);
    case Op::Ite:
        return l.ite(ks[0], ks[1], ks[2]);
    case Op::Eq:
        return l.eq(ks[0], ks[1]);
    case Op::Distinct:
        return l.distinct(ks);
    case Op::Lt:
        return l.lt(ks[0], ks[1]);
    case Op::Le:
        return l.le(ks[0], ks[1]);
    case Op::Add:
        return l.add(ks);
    case Op::Sub:
        return l.sub(ks[0], ks[1]);
    case Op::Mul:
        return l.mul(ks);
    case Op::Neg:
        return l.neg(ks[0]);
    case Op::Div:
        return l.div(ks[0], ks[1]);
    case Op::Mod:
        return l.mod(ks[0], ks[1]);
    case Op::Forall:
    case Op::Exists: {
        std::vector<keel::logic::Binder> bs;
        for (int b = levels; b < inner; ++b) {
            bs.push_back({n.bound_prefix + std::to_string(b), Sort::Int});
        }
        return s.op == Op::Forall ? l.forall(bs, ks[0]) : l.exists(bs, ks[0]);
    }
    }
    return l.truth(true);
}

inline keel::logic::Query build(Logic& l, const QueryShape& q, const Names& n) {
    keel::logic::Query out;
    for (const Shape& a : q.assumptions) {
        out.assumptions.push_back(build(l, a, n));
    }
    out.goal = build(l, q.goal, n);
    return out;
}

} // namespace logic_gen
