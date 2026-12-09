// A RapidCheck generator of well-typed W1 programs as source text (KEEL-021), for the type checker
// laws TC-001 and TC-002. Each program is
//   fn inc8(x: u8) -> u8 = x +% 1
//   fn pos(x: i32) -> bool = x > 0
//   fn wide(x: u8) -> u64 = x as u64
//   spec fn s8(x: u8) -> u8 = x  (and s32, s64, sb)
//   fn f(a: u8, b: i32, c: u64, d: bool, xs: &[u8; 4], ys: &[u64], p: &u8) -> R {
//       ghost let g8: u8 = a  (and g32, g64, gb)
//       <an expression of type R>
//   }
// with arrays, slices, references and `for` loops among the forms (KEEL-024), and every leaf (a
// literal or a parameter) is recorded with its position and type, so a law can
// replace one with a value of another type.
#pragma once

#include <rapidcheck.h>

#include <array>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

namespace typed_gen {

enum class Ty { U8, I32, U64, Bool };
inline const char* name(Ty t) {
    static constexpr std::array<const char*, 4> kNames = {"u8", "i32", "u64", "bool"};
    return kNames.at(static_cast<std::size_t>(t));
}
// A ghost variable and a spec function call of each type, for the mode laws (KEEL-022).
inline std::string ghost_of(Ty t) {
    static constexpr std::array<const char*, 4> kGhost = {"g8", "g32", "g64", "gb"};
    return kGhost.at(static_cast<std::size_t>(t));
}
inline std::string spec_of(Ty t) {
    static constexpr std::array<const char*, 4> kSpec = {"s8(a)", "s32(b)", "s64(c)", "sb(d)"};
    return kSpec.at(static_cast<std::size_t>(t));
}
inline const char* param(Ty t) {
    static constexpr std::array<const char*, 4> kParams = {"a", "b", "c", "d"};
    return kParams.at(static_cast<std::size_t>(t));
}

struct Leaf {
    std::size_t pos = 0;
    std::size_t len = 0;
    Ty ty = Ty::U8;
};

struct Node {
    std::string text;
    std::vector<Leaf> leaves; // positions relative to text
};

// Concatenates parts, shifting each part's leaves to where it lands.
inline Node join(std::initializer_list<std::variant<std::string, Node>> parts) {
    Node out;
    for (const auto& p : parts) {
        if (const auto* s = std::get_if<std::string>(&p)) {
            out.text += *s;
            continue;
        }
        const Node& n = std::get<Node>(p);
        for (Leaf l : n.leaves) {
            l.pos += out.text.size();
            out.leaves.push_back(l);
        }
        out.text += n.text;
    }
    return out;
}

inline Node leaf(std::string text, Ty t) {
    Node n;
    n.leaves.push_back(Leaf{0, text.size(), t});
    n.text = std::move(text);
    return n;
}

inline rc::Gen<Node> expr(Ty t, int depth);
inline rc::Gen<Node> lazy(Ty t, int depth) {
    return rc::gen::lazy([t, depth] { return expr(t, depth); });
}

inline bool is_int(Ty t) {
    return t != Ty::Bool;
}

inline rc::Gen<Node> leaves(Ty t) {
    if (t == Ty::Bool) {
        return rc::gen::oneOf(rc::gen::just(leaf("true", t)), rc::gen::just(leaf("false", t)),
                              rc::gen::just(leaf("d", t)));
    }
    return rc::gen::oneOf(
        rc::gen::map(rc::gen::inRange(0, 100), [t](int v) { return leaf(std::to_string(v), t); }),
        rc::gen::just(leaf(param(t), t)));
}

// `(e as usize)`: an index or a bound made from a u8 expression.
inline rc::Gen<Node> usize_of(int d) {
    return rc::gen::map(lazy(Ty::U8, d),
                        [](const Node& x) { return join({"(", x, " as usize)"}); });
}

// The KEEL-024 forms of one integer type: an element, a length, a dereference, an annotated array
// literal indexed, and a `for` loop that sums.
inline rc::Gen<Node> sequences(Ty t, int d) {
    const std::string ty = name(t);
    const auto literal =
        rc::gen::map(rc::gen::tuple(lazy(t, d), lazy(t, d), usize_of(d)),
                     [ty](const std::tuple<Node, Node, Node>& x) {
                         return join({"{\n        let v: [" + ty + "; 2] = [", std::get<0>(x), ", ",
                                      std::get<1>(x), "]\n        v[", std::get<2>(x), "]\n    }"});
                     });
    const auto loop = rc::gen::map(
        rc::gen::tuple(lazy(t, d), usize_of(d), lazy(t, d)),
        [ty](const std::tuple<Node, Node, Node>& x) {
            return join({"{\n        var acc: " + ty + " = ", std::get<0>(x),
                         "\n        for i in 0..", std::get<1>(x), " {\n            acc = acc +% ",
                         std::get<2>(x), "\n        }\n        acc\n    }"});
        });
    if (t == Ty::U8) {
        const auto element =
            rc::gen::map(usize_of(d), [](const Node& i) { return join({"xs[", i, "]"}); });
        return rc::gen::oneOf(element, rc::gen::just(Node{"(*p)", {}}), literal, loop);
    }
    if (t == Ty::U64) {
        const auto element =
            rc::gen::map(usize_of(d), [](const Node& i) { return join({"ys[", i, "]"}); });
        return rc::gen::oneOf(element, rc::gen::just(Node{"(ys.len as u64)", {}}),
                              rc::gen::just(Node{"(xs.len as u64)", {}}), literal, loop);
    }
    return rc::gen::oneOf(literal, loop);
}

inline rc::Gen<Node> expr(Ty t, int depth) {
    if (depth <= 0) {
        return leaves(t);
    }
    const int d = depth - 1;
    const auto any_int = rc::gen::element(Ty::U8, Ty::I32, Ty::U64);
    const auto if_ = rc::gen::map(rc::gen::tuple(lazy(Ty::Bool, d), lazy(t, d), lazy(t, d)),
                                  [](const std::tuple<Node, Node, Node>& x) {
                                      return join({"(if ", std::get<0>(x), " { ", std::get<1>(x),
                                                   " } else { ", std::get<2>(x), " })"});
                                  });
    const auto let =
        rc::gen::map(rc::gen::pair(lazy(t, d), lazy(t, d)), [t](const std::pair<Node, Node>& x) {
            return join({"{\n        let v: " + std::string(name(t)) + " = ", x.first,
                         "\n        (", x.second, ")\n    }"});
        });
    if (t == Ty::Bool) {
        const auto cmp = rc::gen::mapcat(any_int, [d](Ty it) {
            return rc::gen::map(
                rc::gen::tuple(
                    rc::gen::element(std::string(" == "), std::string(" < "), std::string(" >= ")),
                    lazy(it, d), lazy(it, d)),
                [](const std::tuple<std::string, Node, Node>& x) {
                    return join({"(", std::get<1>(x), std::get<0>(x), std::get<2>(x), ")"});
                });
        });
        const auto logic = rc::gen::map(
            rc::gen::tuple(rc::gen::element(std::string(" && "), std::string(" || ")), lazy(t, d),
                           lazy(t, d)),
            [](const std::tuple<std::string, Node, Node>& x) {
                return join({"(", std::get<1>(x), std::get<0>(x), std::get<2>(x), ")"});
            });
        const auto pos =
            rc::gen::map(lazy(Ty::I32, d), [](const Node& x) { return join({"pos(", x, ")"}); });
        return rc::gen::weightedOneOf<Node>(
            {{3, leaves(t)}, {2, cmp}, {2, logic}, {1, pos}, {1, if_}, {1, let}});
    }
    const auto arith =
        rc::gen::map(rc::gen::tuple(rc::gen::element(std::string(" +% "), std::string(" *% "),
                                                     std::string(" & ")),
                                    lazy(t, d), lazy(t, d)),
                     [](const std::tuple<std::string, Node, Node>& x) {
                         return join({"(", std::get<1>(x), std::get<0>(x), std::get<2>(x), ")"});
                     });
    const auto cast = rc::gen::mapcat(any_int, [t, d](Ty from) {
        return rc::gen::map(lazy(from, d), [t](const Node& x) {
            return join({"(", x, " as " + std::string(name(t)) + ")"});
        });
    });
    if (t == Ty::U8) {
        const auto inc8 =
            rc::gen::map(lazy(Ty::U8, d), [](const Node& x) { return join({"inc8(", x, ")"}); });
        return rc::gen::weightedOneOf<Node>({{3, leaves(t)},
                                             {2, arith},
                                             {1, cast},
                                             {1, if_},
                                             {1, let},
                                             {1, inc8},
                                             {1, sequences(t, d)}});
    }
    if (t == Ty::U64) {
        const auto wide =
            rc::gen::map(lazy(Ty::U8, d), [](const Node& x) { return join({"wide(", x, ")"}); });
        return rc::gen::weightedOneOf<Node>({{3, leaves(t)},
                                             {2, arith},
                                             {1, cast},
                                             {1, if_},
                                             {1, let},
                                             {1, wide},
                                             {1, sequences(t, d)}});
    }
    return rc::gen::weightedOneOf<Node>(
        {{3, leaves(t)}, {2, arith}, {1, cast}, {1, if_}, {1, let}, {1, sequences(t, d)}});
}

struct Program {
    std::string text;
    std::vector<Leaf> leaves; // absolute positions in text
    Ty ret = Ty::U8;
};

inline rc::Gen<Program> program() {
    return rc::gen::mapcat(rc::gen::element(Ty::U8, Ty::I32, Ty::U64, Ty::Bool), [](Ty ret) {
        return rc::gen::map(expr(ret, 4), [ret](const Node& body) {
            const Node all =
                join({"fn inc8(x: u8) -> u8 = x +% 1\n\nfn pos(x: i32) -> bool = x > 0\n\n"
                      "fn wide(x: u8) -> u64 = x as u64\n\n"
                      "spec fn s8(x: u8) -> u8 = x\n\nspec fn s32(x: i32) -> i32 = x\n\n"
                      "spec fn s64(x: u64) -> u64 = x\n\nspec fn sb(x: bool) -> bool = x\n\n"
                      "fn f(a: u8, b: i32, c: u64, d: bool, xs: &[u8; 4], ys: &[u64], p: &u8) -> " +
                          std::string(name(ret)) +
                          " {\n    ghost let g8: u8 = a\n    ghost let g32: i32 = b\n"
                          "    ghost let g64: u64 = c\n    ghost let gb: bool = d\n    ",
                      body, "\n}\n"});
            return Program{all.text, all.leaves, ret};
        });
    });
}

} // namespace typed_gen
