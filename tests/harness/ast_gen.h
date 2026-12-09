// A RapidCheck generator of well-formed syntax trees (W1 KEEL-014, W2 KEEL-016, W3 KEEL-017), for
// laws PARSE-001 and PARSE-009. W3 includes spec fn, lemma, law, ghost let and reveal (KEEL-018).
//
// RapidCheck values must be copyable and shrinkable, so the generator produces a plain description
// (GenExpr, GenStmt, GenItem); build() turns it into real AST nodes in an Arena. Every W1 node kind
// can appear, nested to a bounded depth, in any combination the grammar allows; the printer must
// add whatever parentheses the grouping needs.
#pragma once

#include "keel/ast.h"

#include <rapidcheck.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ast_gen {

struct GenStmt;

// A pattern (W3). kind is a PatternKind. Literal: `text` is the literal ("-1" for a negative int).
// Binding: `text` the name. Path/Tuple/Struct: `text` the path. Range: `text`..`text2`, `flag` for
// `..=`. Tuple: `kids` the elements. Struct: `fields`, and for each with has_sub, the next kid.
struct GenPattern {
    keel::ast::PatternKind kind = keel::ast::PatternKind::Wildcard;
    std::string text;
    std::string text2;
    bool flag = false;
    std::vector<GenPattern> kids;
    std::vector<std::string> fields;
    std::vector<bool> has_sub;
};

struct GenExpr {
    keel::ast::ExprKind kind = keel::ast::ExprKind::Name;
    std::string text;           // literal text, name, field name, or the cast's type
    int op = 0;                 // BinOp, UnOp, or Bool value
    std::vector<int> ops;       // Chain operators
    std::vector<GenExpr> kids;  // operands, callee + args, base + index, cond + then + else
    std::vector<GenStmt> stmts; // Block statements
    bool has_tail = false;      // Block: the last kid is the tail
    // Quant: a range binder has kids [range, body] and `text` = variable; a typed binder has
    // `params` and kids [body]. With `has_trigger`, the trigger is the last kid.
    std::vector<std::pair<std::string, std::string>> params;
    bool has_trigger = false;
    // StructLit: `text` the path, `fields` the names, kids the values. Match: kids[0] the subject;
    // then per arm i, pats[i], and from the kids, the guard (if guards[i]) and the body.
    std::vector<std::string> fields;
    std::vector<GenPattern> pats;
    std::vector<bool> guards;
};

struct GenStmt {
    keel::ast::StmtKind kind = keel::ast::StmtKind::Expr;
    std::string name;   // let/var name ("_" for a wildcard let); Reveal: the path
    std::string type;   // optional annotation ("" for none); Reveal: the fuel ("" for none)
    bool ghost = false; // ghost let (W3)
    int op = 0;         // AssignOp
    std::vector<GenExpr>
        exprs; // init | place, value | value (may be empty for return) | cond/range, body
    std::vector<std::pair<int, GenExpr>> clauses; // While/For: LoopClauseKind, expr
};

// W3 items (KEEL-017); None is a use, const or fn as before.
enum class W3Item : std::uint8_t { None, Struct, Enum, Alias, Impl, Test, Law };

struct GenItem {
    W3Item w3 = W3Item::None;
    // Struct: params are the fields, field_pub their `pub`, contracts[0] (if any) the invariant.
    // Enum: variants. Alias: ret the type, contracts[0] (if any) the where clause. Impl: name the
    // trait path ("" for none), ret the type, inner the items. Test: name the string, body a block.
    std::vector<bool> field_pub;
    std::vector<std::pair<std::string, std::vector<std::string>>> variants;
    std::vector<GenItem> inner;
    // Law: params, contracts[0] the rule, body the proof block if has_proof. Fn: spec and lemma.
    bool has_proof = false;
    bool is_spec = false;
    bool is_lemma = false;
    bool is_use = false;
    bool is_const = false; // const name: ret = value (value in body)
    bool is_pub = false;
    std::string name;                                        // fn name, or the use path
    std::vector<std::pair<std::string, std::string>> params; // name, type
    std::string ret;                                         // "" for none
    std::vector<std::pair<int, GenExpr>> contracts;          // ContractKind, expr
    GenExpr body; // a Block, or any expression with expr_body
    bool expr_body = false;
};

// ---- Vocabulary: never keywords, always valid tokens.

inline const std::vector<std::string>& names() {
    static const std::vector<std::string> v = {"a", "b", "x", "y", "n", "io", "len_of"};
    return v;
}
inline const std::vector<std::string>& types() {
    static const std::vector<std::string> v = {
        "u8", "u32", "u64", "bool", "std.io.File", "never", "()", "&u32", "&mut u64", "&[u8]",
        "[u8; 4]", "[u32]", "&mut [i32; 64]", "& &u8", "&mut &[u32]", "& &mut u16",
        // W3: type arguments; `>>` closes two at once
        "Option<u32>", "Map<u8, Option<u64>>", "&[Option<u8>; 2]"};
    return v;
}

// ---- Generators

using keel::ast::ExprKind;
using keel::ast::StmtKind;

inline rc::Gen<GenExpr> gen_expr(int depth);
inline rc::Gen<GenStmt> gen_stmt(int depth);
inline rc::Gen<GenExpr> gen_block(int depth);
// Deferred: building every sub-generator eagerly is exponential in the depth.
inline rc::Gen<GenExpr> lazy_expr(int depth) {
    return rc::gen::lazy([depth] { return gen_expr(depth); });
}
inline rc::Gen<GenStmt> lazy_stmt(int depth) {
    return rc::gen::lazy([depth] { return gen_stmt(depth); });
}
inline rc::Gen<GenExpr> lazy_block(int depth) {
    return rc::gen::lazy([depth] { return gen_block(depth); });
}

inline GenExpr leaf(ExprKind k, std::string text, int op = 0) {
    GenExpr e;
    e.kind = k;
    e.text = std::move(text);
    e.op = op;
    return e;
}

inline rc::Gen<GenExpr> gen_leaf() {
    return rc::gen::oneOf(
        rc::gen::just(leaf(ExprKind::SelfValue, "")),
        rc::gen::map(
            rc::gen::elementOf(std::vector<std::string>{"0", "1", "42", "0xFF", "255u8", "1_000"}),
            [](const std::string& t) { return leaf(ExprKind::Int, t); }),
        rc::gen::map(rc::gen::arbitrary<bool>(),
                     [](bool b) { return leaf(ExprKind::Bool, "", b ? 1 : 0); }),
        rc::gen::map(rc::gen::elementOf(std::vector<std::string>{"\"hi\"", "\"a\\nb\"", "\"\""}),
                     [](const std::string& t) { return leaf(ExprKind::Str, t); }),
        rc::gen::just(leaf(ExprKind::Byte, "b'a'")), rc::gen::just(leaf(ExprKind::Result, "")),
        rc::gen::map(rc::gen::elementOf(names()),
                     [](const std::string& t) { return leaf(ExprKind::Name, t); }));
}

inline GenPattern pat(keel::ast::PatternKind k, std::string text = "") {
    GenPattern p;
    p.kind = k;
    p.text = std::move(text);
    return p;
}

inline rc::Gen<GenPattern> gen_pattern(int depth) {
    using keel::ast::PatternKind;
    const auto lits = std::vector<std::string>{"0", "-1", "42", "\"s\"", "b'a'", "true", "false"};
    const auto bounds = std::vector<std::string>{"0", "-5", "9", "b'a'", "b'z'"};
    const auto leaves = rc::gen::oneOf(
        rc::gen::just(pat(PatternKind::Wildcard)),
        rc::gen::map(rc::gen::elementOf(lits),
                     [](const std::string& t) { return pat(PatternKind::Literal, t); }),
        rc::gen::map(rc::gen::elementOf(names()),
                     [](const std::string& t) { return pat(PatternKind::Binding, t); }),
        rc::gen::map(rc::gen::elementOf(std::vector<std::string>{"Shape.Empty", "a.b.C"}),
                     [](const std::string& t) { return pat(PatternKind::Path, t); }),
        rc::gen::map(rc::gen::tuple(rc::gen::elementOf(bounds), rc::gen::elementOf(bounds),
                                    rc::gen::arbitrary<bool>()),
                     [](const std::tuple<std::string, std::string, bool>& t) {
                         GenPattern p = pat(PatternKind::Range, std::get<0>(t));
                         p.text2 = std::get<1>(t);
                         p.flag = std::get<2>(t);
                         return p;
                     }));
    if (depth <= 0) {
        return leaves;
    }
    const auto sub = rc::gen::lazy([depth] { return gen_pattern(depth - 1); });
    const auto tuple = rc::gen::map(
        rc::gen::pair(rc::gen::elementOf(std::vector<std::string>{"Rect", "Shape.Rect"}),
                      rc::gen::mapcat(rc::gen::inRange(0, 3),
                                      [sub](int n) {
                                          return rc::gen::container<std::vector<GenPattern>>(
                                              static_cast<std::size_t>(n), sub);
                                      })),
        [](const std::pair<std::string, std::vector<GenPattern>>& p) {
            GenPattern t = pat(PatternKind::Tuple, p.first);
            t.kids = p.second;
            return t;
        });
    const auto strukt = rc::gen::map(
        rc::gen::mapcat(rc::gen::inRange(0, 3),
                        [sub](int n) {
                            return rc::gen::container<std::vector<rc::Maybe<GenPattern>>>(
                                static_cast<std::size_t>(n), rc::gen::maybe(sub));
                        }),
        [](const std::vector<rc::Maybe<GenPattern>>& fs) {
            GenPattern st = pat(PatternKind::Struct, "Point");
            for (std::size_t i = 0; i < fs.size(); ++i) {
                st.fields.push_back(names()[i]);
                st.has_sub.push_back(static_cast<bool>(fs[i]));
                if (fs[i]) {
                    st.kids.push_back(*fs[i]);
                }
            }
            return st;
        });
    return rc::gen::weightedOneOf<GenPattern>({{3, leaves}, {1, tuple}, {1, strukt}});
}

// A block: up to 3 statements and an optional tail. With no tail, a final expression statement
// gets `;` from the printer (keel-fmt(1) LAYOUT rule 11).
inline rc::Gen<GenExpr> gen_block(int depth) {
    return rc::gen::map(
        rc::gen::tuple(rc::gen::mapcat(rc::gen::inRange(0, 4),
                                       [depth](int n) {
                                           return rc::gen::container<std::vector<GenStmt>>(
                                               static_cast<std::size_t>(n), lazy_stmt(depth));
                                       }),
                       rc::gen::maybe(lazy_expr(depth))),
        [](const std::tuple<std::vector<GenStmt>, rc::Maybe<GenExpr>>& t) {
            GenExpr b;
            b.kind = ExprKind::Block;
            b.stmts = std::get<0>(t);
            if (std::get<1>(t)) {
                b.kids.push_back(*std::get<1>(t));
                b.has_tail = true;
            }
            return b;
        });
}

inline rc::Gen<GenExpr> gen_expr(int depth) {
    if (depth <= 0) {
        return gen_leaf();
    }
    const int d = depth - 1;
    const auto node = [](ExprKind k, int op, std::vector<GenExpr> kids, std::string text = "") {
        GenExpr e;
        e.kind = k;
        e.op = op;
        e.kids = std::move(kids);
        e.text = std::move(text);
        return e;
    };
    const auto binary = rc::gen::map(
        rc::gen::tuple(rc::gen::inRange(0, 25), lazy_expr(d), lazy_expr(d)),
        [node](const std::tuple<int, GenExpr, GenExpr>& t) {
            return node(ExprKind::Binary, std::get<0>(t), {std::get<1>(t), std::get<2>(t)});
        });
    const auto chain = rc::gen::map(
        rc::gen::tuple(rc::gen::container<std::vector<int>>(2, rc::gen::inRange(4, 10)),
                       rc::gen::container<std::vector<GenExpr>>(3, lazy_expr(d))),
        [](const std::tuple<std::vector<int>, std::vector<GenExpr>>& t) {
            GenExpr e;
            e.kind = ExprKind::Chain;
            e.ops = std::get<0>(t);
            e.kids = std::get<1>(t);
            return e;
        });
    const auto unary = rc::gen::map(rc::gen::pair(rc::gen::inRange(0, 5), lazy_expr(d)),
                                    [node](const std::pair<int, GenExpr>& p) {
                                        return node(ExprKind::Unary, p.first, {p.second});
                                    });
    const auto cast = rc::gen::map(
        rc::gen::pair(rc::gen::elementOf(std::vector<std::string>{"u8", "u64", "std.num.Wide"}),
                      lazy_expr(d)),
        [node](const std::pair<std::string, GenExpr>& p) {
            return node(ExprKind::Cast, 0, {p.second}, p.first);
        });
    const auto call = rc::gen::map(
        rc::gen::pair(lazy_expr(d),
                      rc::gen::mapcat(rc::gen::inRange(0, 3),
                                      [d](int n) {
                                          return rc::gen::container<std::vector<GenExpr>>(
                                              static_cast<std::size_t>(n), lazy_expr(d));
                                      })),
        [node](const std::pair<GenExpr, std::vector<GenExpr>>& p) {
            std::vector<GenExpr> kids{p.first};
            kids.insert(kids.end(), p.second.begin(), p.second.end());
            return node(ExprKind::Call, 0, kids);
        });
    const auto field =
        rc::gen::map(rc::gen::pair(lazy_expr(d),
                                   rc::gen::elementOf(std::vector<std::string>{"len", "f", "MAX"})),
                     [node](const std::pair<GenExpr, std::string>& p) {
                         return node(ExprKind::Field, 0, {p.first}, p.second);
                     });
    const auto index = rc::gen::map(rc::gen::pair(lazy_expr(d), lazy_expr(d)),
                                    [node](const std::pair<GenExpr, GenExpr>& p) {
                                        return node(ExprKind::Index, 0, {p.first, p.second});
                                    });
    const auto try_ = rc::gen::map(
        lazy_expr(d), [node](const GenExpr& e) { return node(ExprKind::Try, 0, {e}); });
    const auto if_ =
        rc::gen::map(rc::gen::tuple(lazy_expr(d), lazy_block(d), rc::gen::inRange(0, 3),
                                    lazy_block(d), lazy_expr(d)),
                     [node](const std::tuple<GenExpr, GenExpr, int, GenExpr, GenExpr>& t) {
                         std::vector<GenExpr> kids{std::get<0>(t), std::get<1>(t)};
                         const int shape = std::get<2>(t); // 0 no else, 1 else block, 2 else if
                         if (shape == 1) {
                             kids.push_back(std::get<3>(t));
                         } else if (shape == 2) {
                             GenExpr inner =
                                 node(ExprKind::If, 0, {std::get<4>(t), std::get<3>(t)});
                             kids.push_back(inner);
                         }
                         return node(ExprKind::If, 0, kids);
                     });
    const auto array = rc::gen::map(
        rc::gen::mapcat(rc::gen::inRange(0, 4),
                        [d](int n) {
                            return rc::gen::container<std::vector<GenExpr>>(
                                static_cast<std::size_t>(n), lazy_expr(d));
                        }),
        [node](const std::vector<GenExpr>& elems) { return node(ExprKind::Array, 0, elems); });
    const auto repeat = rc::gen::map(rc::gen::pair(lazy_expr(d), lazy_expr(d)),
                                     [node](const std::pair<GenExpr, GenExpr>& p) {
                                         return node(ExprKind::Repeat, 0, {p.first, p.second});
                                     });
    const auto old = rc::gen::map(lazy_expr(d),
                                  [node](const GenExpr& e) { return node(ExprKind::Old, 0, {e}); });
    const auto quant = rc::gen::map(
        rc::gen::tuple(rc::gen::arbitrary<bool>(), rc::gen::arbitrary<bool>(),
                       rc::gen::elementOf(names()), lazy_expr(d), lazy_expr(d),
                       rc::gen::maybe(lazy_expr(d))),
        [node](const std::tuple<bool, bool, std::string, GenExpr, GenExpr, rc::Maybe<GenExpr>>& t) {
            const auto& [forall, typed, var, range, body, trigger] = t;
            GenExpr q = node(ExprKind::Quant, forall ? 1 : 0, {});
            if (typed) {
                q.params = {{var, "int"}, {"y", "u32"}};
                q.kids = {body};
            } else {
                q.text = var;
                q.kids = {range, body};
            }
            if (trigger) {
                q.kids.push_back(*trigger);
                q.has_trigger = true;
            }
            return q;
        });
    const auto struct_lit = rc::gen::map(
        rc::gen::pair(rc::gen::elementOf(std::vector<std::string>{"Point", "geo.Point"}),
                      rc::gen::mapcat(rc::gen::inRange(0, 3),
                                      [d](int n) {
                                          return rc::gen::container<std::vector<GenExpr>>(
                                              static_cast<std::size_t>(n), lazy_expr(d));
                                      })),
        [](const std::pair<std::string, std::vector<GenExpr>>& p) {
            GenExpr e;
            e.kind = ExprKind::StructLit;
            e.text = p.first;
            e.kids = p.second;
            for (std::size_t i = 0; i < e.kids.size(); ++i) {
                e.fields.push_back(names()[i % names().size()]);
            }
            return e;
        });
    const auto match = rc::gen::map(
        rc::gen::pair(lazy_expr(d),
                      rc::gen::mapcat(
                          rc::gen::inRange(0, 4),
                          [d](int n) {
                              return rc::gen::container<
                                  std::vector<std::tuple<GenPattern, rc::Maybe<GenExpr>, GenExpr>>>(
                                  static_cast<std::size_t>(n),
                                  rc::gen::tuple(gen_pattern(2), rc::gen::maybe(lazy_expr(d)),
                                                 lazy_expr(d)));
                          })),
        [](const std::pair<GenExpr,
                           std::vector<std::tuple<GenPattern, rc::Maybe<GenExpr>, GenExpr>>>& p) {
            GenExpr m;
            m.kind = ExprKind::Match;
            m.kids.push_back(p.first);
            for (const auto& [pat, guard, body] : p.second) {
                m.pats.push_back(pat);
                m.guards.push_back(static_cast<bool>(guard));
                if (guard) {
                    m.kids.push_back(*guard);
                }
                m.kids.push_back(body);
            }
            return m;
        });
    return rc::gen::weightedOneOf<GenExpr>({{4, gen_leaf()},
                                            {1, struct_lit},
                                            {1, match},
                                            {4, binary},
                                            {1, chain},
                                            {2, unary},
                                            {1, cast},
                                            {2, call},
                                            {2, field},
                                            {1, index},
                                            {1, try_},
                                            {1, if_},
                                            {1, lazy_block(d)},
                                            {1, array},
                                            {1, repeat},
                                            {1, old},
                                            {1, quant}});
}

inline rc::Gen<GenStmt> gen_stmt(int depth) {
    const auto stmt = [](StmtKind k, std::vector<GenExpr> exprs) {
        GenStmt s;
        s.kind = k;
        s.exprs = std::move(exprs);
        return s;
    };
    const auto binding =
        rc::gen::map(rc::gen::tuple(rc::gen::arbitrary<bool>(), rc::gen::elementOf(names()),
                                    rc::gen::elementOf(std::vector<std::string>{"", "u32", "bool"}),
                                    lazy_expr(depth)),
                     [stmt](const std::tuple<bool, std::string, std::string, GenExpr>& t) {
                         GenStmt s =
                             stmt(std::get<0>(t) ? StmtKind::Let : StmtKind::Var, {std::get<3>(t)});
                         s.name = std::get<1>(t);
                         s.type = std::get<2>(t);
                         return s;
                     });
    const auto wildcard = rc::gen::map(lazy_expr(depth), [stmt](const GenExpr& e) {
        GenStmt s = stmt(StmtKind::Let, {e});
        s.name = "_";
        return s;
    });
    const auto assign =
        rc::gen::map(rc::gen::tuple(rc::gen::inRange(0, 11), lazy_expr(depth), lazy_expr(depth)),
                     [stmt](const std::tuple<int, GenExpr, GenExpr>& t) {
                         GenStmt s = stmt(StmtKind::Assign, {std::get<1>(t), std::get<2>(t)});
                         s.op = std::get<0>(t);
                         return s;
                     });
    const auto ret =
        rc::gen::map(rc::gen::maybe(lazy_expr(depth)), [stmt](const rc::Maybe<GenExpr>& e) {
            return e ? stmt(StmtKind::Return, {*e}) : stmt(StmtKind::Return, {});
        });
    const auto assert_ = rc::gen::map(
        lazy_expr(depth), [stmt](const GenExpr& e) { return stmt(StmtKind::Assert, {e}); });
    const auto expr = rc::gen::map(lazy_expr(depth),
                                   [stmt](const GenExpr& e) { return stmt(StmtKind::Expr, {e}); });
    const auto clauses = rc::gen::mapcat(rc::gen::inRange(0, 3), [depth](int n) {
        return rc::gen::container<std::vector<std::pair<int, GenExpr>>>(
            static_cast<std::size_t>(n), rc::gen::pair(rc::gen::inRange(0, 2), lazy_expr(depth)));
    });
    const auto while_ = rc::gen::map(
        rc::gen::tuple(lazy_expr(depth), clauses, lazy_block(depth)),
        [stmt](const std::tuple<GenExpr, std::vector<std::pair<int, GenExpr>>, GenExpr>& t) {
            GenStmt s = stmt(StmtKind::While, {std::get<0>(t), std::get<2>(t)});
            s.clauses = std::get<1>(t);
            return s;
        });
    const auto for_ = rc::gen::map(
        rc::gen::tuple(rc::gen::elementOf(names()), lazy_expr(depth), clauses, lazy_block(depth)),
        [stmt](const std::tuple<std::string, GenExpr, std::vector<std::pair<int, GenExpr>>,
                                GenExpr>& t) {
            GenStmt s = stmt(StmtKind::For, {std::get<1>(t), std::get<3>(t)});
            s.name = std::get<0>(t);
            s.clauses = std::get<2>(t);
            return s;
        });
    const auto jump = rc::gen::map(rc::gen::arbitrary<bool>(), [stmt](bool b) {
        return stmt(b ? StmtKind::Break : StmtKind::Continue, {});
    });
    const auto ghost = rc::gen::map(rc::gen::pair(rc::gen::elementOf(names()), lazy_expr(depth)),
                                    [stmt](const std::pair<std::string, GenExpr>& p) {
                                        GenStmt s = stmt(StmtKind::Let, {p.second});
                                        s.name = p.first;
                                        s.ghost = true;
                                        return s;
                                    });
    const auto reveal = rc::gen::map(
        rc::gen::pair(rc::gen::elementOf(std::vector<std::string>{"sorted", "std.seq.reverse"}),
                      rc::gen::elementOf(std::vector<std::string>{"", "2", "10"})),
        [stmt](const std::pair<std::string, std::string>& p) {
            GenStmt s = stmt(StmtKind::Reveal, {});
            s.name = p.first;
            s.type = p.second;
            return s;
        });
    return rc::gen::weightedOneOf<GenStmt>({{2, binding},
                                            {1, wildcard},
                                            {2, assign},
                                            {1, ret},
                                            {1, assert_},
                                            {2, expr},
                                            {1, while_},
                                            {1, for_},
                                            {1, jump},
                                            {1, ghost},
                                            {1, reveal}});
}

inline rc::Gen<std::vector<std::pair<std::string, std::string>>> gen_fields(int lo, int hi) {
    return rc::gen::mapcat(rc::gen::inRange(lo, hi), [](int n) {
        return rc::gen::container<std::vector<std::pair<std::string, std::string>>>(
            static_cast<std::size_t>(n),
            rc::gen::pair(rc::gen::elementOf(names()), rc::gen::elementOf(types())));
    });
}

// An item inside an impl: a fn, maybe taking self first, or a const.
inline rc::Gen<GenItem> gen_impl_member() {
    return rc::gen::map(rc::gen::tuple(rc::gen::arbitrary<bool>(),
                                       rc::gen::elementOf(std::vector<std::string>{
                                           "", "self", "&self", "&mut self"}),
                                       rc::gen::elementOf(names()), gen_fields(0, 3),
                                       rc::gen::arbitrary<bool>(), lazy_expr(2), lazy_block(2)),
                        [](const std::tuple<bool, std::string, std::string,
                                            std::vector<std::pair<std::string, std::string>>, bool,
                                            GenExpr, GenExpr>& t) {
                            GenItem it;
                            it.is_pub = std::get<0>(t);
                            if (!std::get<1>(t).empty()) {
                                it.params.emplace_back(std::get<1>(t), "");
                            }
                            it.name = std::get<2>(t);
                            for (const auto& p : std::get<3>(t)) {
                                it.params.push_back(p);
                            }
                            it.expr_body = std::get<4>(t);
                            it.body = it.expr_body ? std::get<5>(t) : std::get<6>(t);
                            return it;
                        });
}

inline rc::Gen<GenItem> gen_w3_item() {
    const auto one_contract = [](const rc::Maybe<GenExpr>& e) {
        std::vector<std::pair<int, GenExpr>> out;
        if (e) {
            out.emplace_back(0, *e);
        }
        return out;
    };
    const auto strukt = rc::gen::map(
        rc::gen::tuple(rc::gen::arbitrary<bool>(), gen_fields(0, 4),
                       rc::gen::container<std::vector<bool>>(3, rc::gen::arbitrary<bool>()),
                       rc::gen::maybe(lazy_expr(2))),
        [one_contract](const std::tuple<bool, std::vector<std::pair<std::string, std::string>>,
                                        std::vector<bool>, rc::Maybe<GenExpr>>& t) {
            GenItem it;
            it.w3 = W3Item::Struct;
            it.is_pub = std::get<0>(t);
            it.name = "Point";
            it.params = std::get<1>(t);
            for (std::size_t i = 0; i < it.params.size(); ++i) {
                it.field_pub.push_back(std::get<2>(t)[i % 3]);
            }
            it.contracts = one_contract(std::get<3>(t));
            return it;
        });
    const auto enm = rc::gen::map(
        rc::gen::pair(rc::gen::arbitrary<bool>(),
                      rc::gen::mapcat(
                          rc::gen::inRange(0, 4),
                          [](int n) {
                              return rc::gen::container<std::vector<std::vector<std::string>>>(
                                  static_cast<std::size_t>(n),
                                  rc::gen::mapcat(rc::gen::inRange(0, 3), [](int k) {
                                      return rc::gen::container<std::vector<std::string>>(
                                          static_cast<std::size_t>(k), rc::gen::elementOf(types()));
                                  }));
                          })),
        [](const std::pair<bool, std::vector<std::vector<std::string>>>& p) {
            GenItem it;
            it.w3 = W3Item::Enum;
            it.is_pub = p.first;
            it.name = "Shape";
            const std::vector<std::string> vnames = {"Empty", "Rect", "Circle"};
            for (std::size_t i = 0; i < p.second.size(); ++i) {
                it.variants.emplace_back(vnames[i % vnames.size()], p.second[i]);
            }
            return it;
        });
    const auto alias =
        rc::gen::map(rc::gen::tuple(rc::gen::arbitrary<bool>(), rc::gen::elementOf(types()),
                                    rc::gen::maybe(lazy_expr(2))),
                     [one_contract](const std::tuple<bool, std::string, rc::Maybe<GenExpr>>& t) {
                         GenItem it;
                         it.w3 = W3Item::Alias;
                         it.is_pub = std::get<0>(t);
                         it.name = "Port";
                         it.ret = std::get<1>(t);
                         it.contracts = one_contract(std::get<2>(t));
                         return it;
                     });
    const auto impl = rc::gen::map(
        rc::gen::tuple(rc::gen::elementOf(std::vector<std::string>{"", "Show", "fmt.Show"}),
                       rc::gen::elementOf(std::vector<std::string>{"Point", "Ring", "Option<u8>"}),
                       rc::gen::mapcat(rc::gen::inRange(0, 3),
                                       [](int n) {
                                           return rc::gen::container<std::vector<GenItem>>(
                                               static_cast<std::size_t>(n), gen_impl_member());
                                       })),
        [](const std::tuple<std::string, std::string, std::vector<GenItem>>& t) {
            GenItem it;
            it.w3 = W3Item::Impl;
            it.name = std::get<0>(t);
            it.ret = std::get<1>(t);
            it.inner = std::get<2>(t);
            return it;
        });
    const auto test = rc::gen::map(
        rc::gen::pair(rc::gen::elementOf(std::vector<std::string>{"\"adds\"", "\"ring wraps\""}),
                      lazy_block(2)),
        [](const std::pair<std::string, GenExpr>& p) {
            GenItem it;
            it.w3 = W3Item::Test;
            it.name = p.first;
            it.body = p.second;
            return it;
        });
    const auto law =
        rc::gen::map(rc::gen::tuple(rc::gen::arbitrary<bool>(), gen_fields(0, 3), lazy_expr(2),
                                    rc::gen::maybe(lazy_block(2))),
                     [](const std::tuple<bool, std::vector<std::pair<std::string, std::string>>,
                                         GenExpr, rc::Maybe<GenExpr>>& t) {
                         GenItem it;
                         it.w3 = W3Item::Law;
                         it.is_pub = std::get<0>(t);
                         it.name = "rule";
                         it.params = std::get<1>(t);
                         it.contracts.emplace_back(0, std::get<2>(t));
                         if (std::get<3>(t)) {
                             it.has_proof = true;
                             it.body = *std::get<3>(t);
                         }
                         return it;
                     });
    return rc::gen::oneOf(strukt, enm, alias, impl, test, law);
}

inline rc::Gen<GenItem> gen_item() {
    const auto use =
        rc::gen::map(rc::gen::elementOf(std::vector<std::string>{"std.io", "std.mem", "a"}),
                     [](const std::string& p) {
                         GenItem it;
                         it.is_use = true;
                         it.name = p;
                         return it;
                     });
    const auto fn = rc::gen::map(
        rc::gen::tuple(
            rc::gen::arbitrary<bool>(), rc::gen::elementOf(names()),
            rc::gen::mapcat(
                rc::gen::inRange(0, 4),
                [](int n) {
                    return rc::gen::container<std::vector<std::pair<std::string, std::string>>>(
                        static_cast<std::size_t>(n),
                        rc::gen::pair(rc::gen::elementOf(names()), rc::gen::elementOf(types())));
                }),
            rc::gen::elementOf(std::vector<std::string>{"", "u32", "bool", "never", "()"}),
            rc::gen::mapcat(rc::gen::inRange(0, 4),
                            [](int n) {
                                return rc::gen::container<std::vector<std::pair<int, GenExpr>>>(
                                    static_cast<std::size_t>(n),
                                    rc::gen::pair(rc::gen::inRange(0, 3), lazy_expr(2)));
                            }),
            rc::gen::arbitrary<bool>(), lazy_expr(3), lazy_block(3)),
        [](const std::tuple<bool, std::string, std::vector<std::pair<std::string, std::string>>,
                            std::string, std::vector<std::pair<int, GenExpr>>, bool, GenExpr,
                            GenExpr>& t) {
            GenItem it;
            it.is_pub = std::get<0>(t);
            it.name = std::get<1>(t);
            it.params = std::get<2>(t);
            it.ret = std::get<3>(t);
            it.contracts = std::get<4>(t);
            it.expr_body = std::get<5>(t);
            it.body = it.expr_body ? std::get<6>(t) : std::get<7>(t);
            return it;
        });
    const auto konst =
        rc::gen::map(rc::gen::tuple(rc::gen::arbitrary<bool>(), rc::gen::elementOf(names()),
                                    rc::gen::elementOf(types()), lazy_expr(2)),
                     [](const std::tuple<bool, std::string, std::string, GenExpr>& t) {
                         GenItem it;
                         it.is_const = true;
                         it.is_pub = std::get<0>(t);
                         it.name = std::get<1>(t);
                         it.ret = std::get<2>(t);
                         it.body = std::get<3>(t);
                         return it;
                     });
    const auto moded = rc::gen::map(rc::gen::pair(fn, rc::gen::inRange(0, 4)),
                                    [](const std::pair<GenItem, int>& p) {
                                        GenItem it = p.first;
                                        it.is_spec = (p.second & 1) != 0; // spec fn, spec lemma
                                        it.is_lemma = (p.second & 2) != 0;
                                        return it;
                                    });
    return rc::gen::weightedOneOf<GenItem>({{1, use}, {1, konst}, {4, moded}, {3, gen_w3_item()}});
}

inline rc::Gen<std::vector<GenItem>> gen_module() {
    return rc::gen::mapcat(rc::gen::inRange(1, 5), [](int n) {
        return rc::gen::container<std::vector<GenItem>>(static_cast<std::size_t>(n), gen_item());
    });
}

// ---- Building real AST nodes (all spans empty: a tree built in memory has no source)

class Builder {
  public:
    Builder(keel::Arena& arena, keel::Interner& names) : arena_(&arena), names_(&names) {}

    const keel::ast::Module& module(const std::vector<GenItem>& items) {
        std::vector<const keel::ast::Item*> out;
        for (const GenItem& g : items) {
            out.push_back(item(g));
        }
        auto* m = arena_->make<keel::ast::Module>();
        m->items = copy(out);
        return *m;
    }

  private:
    template <class T> std::span<const T> copy(const std::vector<T>& v) {
        const std::span<T> out = arena_->make_array<T>(v.size());
        std::copy(v.begin(), v.end(), out.begin());
        return out;
    }
    template <class T, class K> T* make(K kind) {
        T* n = arena_->make<T>();
        n->kind = kind;
        return n;
    }
    keel::ast::Ident ident(const std::string& s) { return keel::ast::Ident{names_->intern(s), {}}; }
    std::span<const keel::ast::Ident> path(const std::string& dotted) {
        std::vector<keel::ast::Ident> segs;
        std::size_t start = 0;
        while (true) {
            const std::size_t dot = dotted.find('.', start);
            segs.push_back(ident(dotted.substr(start, dot - start)));
            if (dot == std::string::npos) {
                return copy(segs);
            }
            start = dot + 1;
        }
    }

    const keel::ast::Type* type(const std::string& t) {
        if (t.starts_with("&")) {
            auto* r = make<keel::ast::RefType>(keel::ast::TypeKind::Ref);
            r->is_mut = t.starts_with("&mut ");
            const std::string rest = t.substr(r->is_mut ? 5 : 1);
            r->inner = type(rest.starts_with(' ') ? rest.substr(1) : rest); // `& &u8`
            return r;
        }
        if (t.starts_with("[")) {
            const std::size_t semi = t.find("; ");
            if (semi == std::string::npos) {
                auto* sl = make<keel::ast::SliceType>(keel::ast::TypeKind::Slice);
                sl->elem = type(t.substr(1, t.size() - 2));
                return sl;
            }
            auto* a = make<keel::ast::ArrayType>(keel::ast::TypeKind::Array);
            a->elem = type(t.substr(1, semi - 1));
            auto* len = make<keel::ast::LitExpr>(ExprKind::Int);
            len->text = names_->intern(t.substr(semi + 2, t.size() - semi - 3));
            a->len = len;
            return a;
        }
        if (t == "never") {
            return make<keel::ast::Type>(keel::ast::TypeKind::Never);
        }
        if (t == "()") {
            return make<keel::ast::Type>(keel::ast::TypeKind::Unit);
        }
        auto* n = make<keel::ast::NamedType>(keel::ast::TypeKind::Named);
        const std::size_t lt = t.find('<');
        if (lt == std::string::npos) {
            n->path = path(t);
            return n;
        }
        n->path = path(t.substr(0, lt));
        std::vector<const keel::ast::Type*> args; // split at top-level commas
        int depth = 0;
        std::size_t start = lt + 1;
        for (std::size_t i = start; i + 1 < t.size(); ++i) {
            depth += t[i] == '<' || t[i] == '[' ? 1 : (t[i] == '>' || t[i] == ']' ? -1 : 0);
            if (depth == 0 && t[i] == ',') {
                args.push_back(type(t.substr(start, i - start)));
                start = i + 2; // ", "
            }
        }
        args.push_back(type(t.substr(start, t.size() - 1 - start)));
        n->args = copy(args);
        return n;
    }

    const keel::ast::Expr* literal_text(const std::string& t) {
        if (t.starts_with("-")) {
            auto* u = make<keel::ast::UnaryExpr>(ExprKind::Unary);
            u->op = keel::ast::UnOp::Neg;
            u->operand = literal_text(t.substr(1));
            return u;
        }
        if (t == "true" || t == "false") {
            auto* l = make<keel::ast::LitExpr>(ExprKind::Bool);
            l->value = t == "true";
            return l;
        }
        const ExprKind k = t.starts_with("\"")
                               ? ExprKind::Str
                               : (t.starts_with("b'") ? ExprKind::Byte : ExprKind::Int);
        auto* l = make<keel::ast::LitExpr>(k);
        l->text = names_->intern(t);
        return l;
    }

    const keel::ast::Pattern* pattern(const GenPattern& g) {
        using keel::ast::PatternKind;
        switch (g.kind) {
        case PatternKind::Literal: {
            auto* l = make<keel::ast::LiteralPattern>(PatternKind::Literal);
            l->value = literal_text(g.text);
            return l;
        }
        case PatternKind::Binding: {
            auto* b = make<keel::ast::BindingPattern>(PatternKind::Binding);
            b->name = ident(g.text);
            return b;
        }
        case PatternKind::Path: {
            auto* p = make<keel::ast::PathPattern>(PatternKind::Path);
            p->path = path(g.text);
            return p;
        }
        case PatternKind::Tuple: {
            auto* t = make<keel::ast::TuplePattern>(PatternKind::Tuple);
            t->path = path(g.text);
            std::vector<const keel::ast::Pattern*> elems;
            for (const GenPattern& k : g.kids) {
                elems.push_back(pattern(k));
            }
            t->elems = copy(elems);
            return t;
        }
        case PatternKind::Struct: {
            auto* st = make<keel::ast::StructPattern>(PatternKind::Struct);
            st->path = path(g.text);
            std::vector<keel::ast::FieldPattern> fields;
            std::size_t next = 0;
            for (std::size_t i = 0; i < g.fields.size(); ++i) {
                keel::ast::FieldPattern f;
                f.name = ident(g.fields[i]);
                f.pattern = g.has_sub[i] ? pattern(g.kids[next++]) : nullptr;
                fields.push_back(f);
            }
            st->fields = copy(fields);
            return st;
        }
        case PatternKind::Range: {
            auto* r = make<keel::ast::RangePattern>(PatternKind::Range);
            r->lo = literal_text(g.text);
            r->hi = literal_text(g.text2);
            r->inclusive = g.flag;
            return r;
        }
        case PatternKind::Wildcard:
        case PatternKind::Error:
            break;
        }
        return make<keel::ast::Pattern>(PatternKind::Wildcard);
    }

    keel::ast::Param param(const std::string& n, const std::string& t) {
        keel::ast::Param p;
        if (n == "self" || n == "&self" || n == "&mut self") {
            p.self_kind = n == "self"    ? keel::ast::SelfKind::Value
                          : n == "&self" ? keel::ast::SelfKind::Ref
                                         : keel::ast::SelfKind::RefMut;
            return p;
        }
        p.name = ident(n);
        p.type = type(t);
        return p;
    }

    const keel::ast::Expr* optional_clause(const GenItem& g) {
        return g.contracts.empty() ? nullptr : expr(g.contracts[0].second);
    }

    const keel::ast::Item* w3_item(const GenItem& g) {
        switch (g.w3) {
        case W3Item::Struct: {
            auto* st = make<keel::ast::StructItem>(keel::ast::ItemKind::Struct);
            st->is_pub = g.is_pub;
            st->name = ident(g.name);
            std::vector<keel::ast::Field> fields;
            for (std::size_t i = 0; i < g.params.size(); ++i) {
                keel::ast::Field f;
                f.is_pub = g.field_pub[i];
                f.name = ident(g.params[i].first);
                f.type = type(g.params[i].second);
                fields.push_back(f);
            }
            st->fields = copy(fields);
            st->invariant = optional_clause(g);
            return st;
        }
        case W3Item::Enum: {
            auto* en = make<keel::ast::EnumItem>(keel::ast::ItemKind::Enum);
            en->is_pub = g.is_pub;
            en->name = ident(g.name);
            std::vector<keel::ast::Variant> variants;
            for (const auto& [name, payload] : g.variants) {
                keel::ast::Variant v;
                v.name = ident(name);
                std::vector<const keel::ast::Type*> ts;
                for (const std::string& t : payload) {
                    ts.push_back(type(t));
                }
                v.payload = copy(ts);
                variants.push_back(v);
            }
            en->variants = copy(variants);
            return en;
        }
        case W3Item::Alias: {
            auto* al = make<keel::ast::AliasItem>(keel::ast::ItemKind::Alias);
            al->is_pub = g.is_pub;
            al->name = ident(g.name);
            al->type = type(g.ret);
            al->where = optional_clause(g);
            return al;
        }
        case W3Item::Impl: {
            auto* im = make<keel::ast::ImplItem>(keel::ast::ItemKind::Impl);
            if (!g.name.empty()) {
                im->trait_path = path(g.name);
            }
            im->type = type(g.ret);
            std::vector<const keel::ast::Item*> items;
            for (const GenItem& inner : g.inner) {
                items.push_back(item(inner));
            }
            im->items = copy(items);
            return im;
        }
        case W3Item::Law: {
            auto* law = make<keel::ast::LawItem>(keel::ast::ItemKind::Law);
            law->is_pub = g.is_pub;
            law->name = ident(g.name);
            std::vector<keel::ast::Param> ps;
            for (const auto& [n, t] : g.params) {
                ps.push_back(param(n, t));
            }
            law->params = copy(ps);
            law->rule = expr(g.contracts[0].second);
            law->proof =
                g.has_proof ? &keel::ast::as<keel::ast::BlockExpr>(*expr(g.body)) : nullptr;
            return law;
        }
        case W3Item::Test: {
            auto* te = make<keel::ast::TestItem>(keel::ast::ItemKind::Test);
            te->name = names_->intern(g.name);
            te->body = &keel::ast::as<keel::ast::BlockExpr>(*expr(g.body));
            return te;
        }
        case W3Item::None:
            break;
        }
        return nullptr;
    }

    const keel::ast::Item* item(const GenItem& g) {
        if (g.w3 != W3Item::None) {
            return w3_item(g);
        }
        if (g.is_const) {
            auto* c = make<keel::ast::ConstItem>(keel::ast::ItemKind::Const);
            c->is_pub = g.is_pub;
            c->name = ident(g.name);
            c->type = type(g.ret);
            c->value = expr(g.body);
            return c;
        }
        if (g.is_use) {
            auto* u = make<keel::ast::UseItem>(keel::ast::ItemKind::Use);
            u->path = path(g.name);
            return u;
        }
        auto* f = make<keel::ast::FnItem>(keel::ast::ItemKind::Fn);
        f->is_pub = g.is_pub;
        f->is_spec = g.is_spec;
        f->is_lemma = g.is_lemma;
        f->name = ident(g.name);
        std::vector<keel::ast::Param> params;
        for (const auto& [n, t] : g.params) {
            params.push_back(param(n, t));
        }
        f->params = copy(params);
        f->ret = g.ret.empty() ? nullptr : type(g.ret);
        std::vector<keel::ast::Contract> contracts;
        for (const auto& [k, e] : g.contracts) {
            contracts.push_back(
                keel::ast::Contract{static_cast<keel::ast::ContractKind>(k), {}, expr(e)});
        }
        f->contracts = copy(contracts);
        f->expr_body = g.expr_body;
        f->body = expr(g.body);
        return f;
    }

    const keel::ast::Stmt* stmt(const GenStmt& g, bool last_without_tail) {
        switch (g.kind) {
        case StmtKind::Let: {
            auto* s = make<keel::ast::LetStmt>(StmtKind::Let);
            s->is_ghost = g.ghost;
            s->name = g.name == "_" ? keel::ast::Ident{} : ident(g.name);
            s->type = g.type.empty() ? nullptr : type(g.type);
            s->init = expr(g.exprs[0]);
            return s;
        }
        case StmtKind::Var: {
            auto* s = make<keel::ast::VarStmt>(StmtKind::Var);
            s->name = ident(g.name);
            s->type = g.type.empty() ? nullptr : type(g.type);
            s->init = expr(g.exprs[0]);
            return s;
        }
        case StmtKind::Assign: {
            auto* s = make<keel::ast::AssignStmt>(StmtKind::Assign);
            s->op = static_cast<keel::ast::AssignOp>(g.op);
            s->place = expr(g.exprs[0]);
            s->value = expr(g.exprs[1]);
            return s;
        }
        case StmtKind::Return: {
            auto* s = make<keel::ast::ReturnStmt>(StmtKind::Return);
            s->value = g.exprs.empty() ? nullptr : expr(g.exprs[0]);
            return s;
        }
        case StmtKind::Assert: {
            auto* s = make<keel::ast::AssertStmt>(StmtKind::Assert);
            s->cond = expr(g.exprs[0]);
            return s;
        }
        case StmtKind::Assume: {
            auto* s = make<keel::ast::AssumeStmt>(StmtKind::Assume);
            s->cond = expr(g.exprs[0]);
            return s;
        }
        case StmtKind::Trusted: {
            auto* t = make<keel::ast::TrustedStmt>(StmtKind::Trusted);
            t->body = &keel::ast::as<keel::ast::BlockExpr>(*expr(g.exprs[0]));
            return t;
        }
        case StmtKind::While: {
            auto* w = make<keel::ast::WhileStmt>(StmtKind::While);
            w->cond = expr(g.exprs[0]);
            w->clauses = clauses(g.clauses);
            w->body = &keel::ast::as<keel::ast::BlockExpr>(*expr(g.exprs[1]));
            return w;
        }
        case StmtKind::For: {
            auto* f = make<keel::ast::ForStmt>(StmtKind::For);
            f->var = ident(g.name);
            f->range = expr(g.exprs[0]);
            f->clauses = clauses(g.clauses);
            f->body = &keel::ast::as<keel::ast::BlockExpr>(*expr(g.exprs[1]));
            return f;
        }
        case StmtKind::Break:
        case StmtKind::Continue:
            return make<keel::ast::Stmt>(g.kind);
        case StmtKind::Reveal: {
            auto* r = make<keel::ast::RevealStmt>(StmtKind::Reveal);
            r->path = path(g.name);
            r->fuel = g.type.empty() ? keel::Symbol{} : names_->intern(g.type);
            return r;
        }
        case StmtKind::Expr:
        case StmtKind::Error:
            break;
        }
        auto* s = make<keel::ast::ExprStmt>(StmtKind::Expr);
        s->expr = expr(g.exprs[0]);
        s->semicolon = last_without_tail; // otherwise it would be the block's value
        return s;
    }

    std::span<const keel::ast::LoopClause> clauses(const std::vector<std::pair<int, GenExpr>>& cs) {
        std::vector<keel::ast::LoopClause> out;
        for (const auto& [k, e] : cs) {
            out.push_back(
                keel::ast::LoopClause{static_cast<keel::ast::LoopClauseKind>(k), {}, expr(e)});
        }
        return copy(out);
    }

    const keel::ast::Expr* expr(const GenExpr& g) {
        switch (g.kind) {
        case ExprKind::SelfValue:
            return make<keel::ast::Expr>(ExprKind::SelfValue);
        case ExprKind::StructLit: {
            auto* sl = make<keel::ast::StructLitExpr>(ExprKind::StructLit);
            sl->path = path(g.text);
            std::vector<keel::ast::FieldInit> fields;
            for (std::size_t i = 0; i < g.fields.size(); ++i) {
                keel::ast::FieldInit f;
                f.name = ident(g.fields[i]);
                f.value = expr(g.kids[i]);
                fields.push_back(f);
            }
            sl->fields = copy(fields);
            return sl;
        }
        case ExprKind::Match: {
            auto* m = make<keel::ast::MatchExpr>(ExprKind::Match);
            m->subject = expr(g.kids[0]);
            std::vector<keel::ast::Arm> arms;
            std::size_t next = 1;
            for (std::size_t i = 0; i < g.pats.size(); ++i) {
                keel::ast::Arm a;
                a.pattern = pattern(g.pats[i]);
                a.guard = g.guards[i] ? expr(g.kids[next++]) : nullptr;
                a.body = expr(g.kids[next++]);
                arms.push_back(a);
            }
            m->arms = copy(arms);
            return m;
        }
        case ExprKind::Array: {
            auto* a = make<keel::ast::ArrayExpr>(ExprKind::Array);
            std::vector<const keel::ast::Expr*> elems;
            for (const GenExpr& k : g.kids) {
                elems.push_back(expr(k));
            }
            a->elems = copy(elems);
            return a;
        }
        case ExprKind::Repeat: {
            auto* r = make<keel::ast::RepeatExpr>(ExprKind::Repeat);
            r->value = expr(g.kids[0]);
            r->count = expr(g.kids[1]);
            return r;
        }
        case ExprKind::Old: {
            auto* o = make<keel::ast::OldExpr>(ExprKind::Old);
            o->inner = expr(g.kids[0]);
            return o;
        }
        case ExprKind::Quant: {
            auto* q = make<keel::ast::QuantExpr>(ExprKind::Quant);
            q->is_forall = g.op != 0;
            std::size_t next = 0;
            if (g.params.empty()) {
                q->var = ident(g.text);
                q->range = expr(g.kids[next++]);
            } else {
                std::vector<keel::ast::Param> ps;
                for (const auto& [n, t] : g.params) {
                    ps.push_back(param(n, t));
                }
                q->typed = copy(ps);
            }
            q->body = expr(g.kids[next++]);
            q->trigger = g.has_trigger ? expr(g.kids[next]) : nullptr;
            return q;
        }
        case ExprKind::Asm: { // text the template token; each kid an `in(reg)` operand (KEEL-082)
            auto* a = make<keel::ast::AsmExpr>(ExprKind::Asm);
            a->tmpl = names_->intern(g.text);
            std::vector<keel::ast::AsmOperand> ops;
            for (const GenExpr& k : g.kids) {
                keel::ast::AsmOperand op;
                op.value = expr(k);
                ops.push_back(op);
            }
            a->operands = copy(ops);
            return a;
        }
        case ExprKind::Int:
        case ExprKind::Str:
        case ExprKind::Byte: {
            auto* l = make<keel::ast::LitExpr>(g.kind);
            l->text = names_->intern(g.text);
            return l;
        }
        case ExprKind::Bool: {
            auto* l = make<keel::ast::LitExpr>(ExprKind::Bool);
            l->value = g.op != 0;
            return l;
        }
        case ExprKind::Name: {
            auto* n = make<keel::ast::NameExpr>(ExprKind::Name);
            n->name = names_->intern(g.text);
            return n;
        }
        case ExprKind::Result:
            return make<keel::ast::Expr>(ExprKind::Result);
        case ExprKind::Unary: {
            auto* u = make<keel::ast::UnaryExpr>(ExprKind::Unary);
            u->op = static_cast<keel::ast::UnOp>(g.op);
            u->operand = expr(g.kids[0]);
            return u;
        }
        case ExprKind::Cast: {
            auto* c = make<keel::ast::CastExpr>(ExprKind::Cast);
            c->value = expr(g.kids[0]);
            c->type = type(g.text);
            return c;
        }
        case ExprKind::Binary: {
            auto* b = make<keel::ast::BinaryExpr>(ExprKind::Binary);
            b->op = static_cast<keel::ast::BinOp>(g.op);
            b->lhs = expr(g.kids[0]);
            b->rhs = expr(g.kids[1]);
            return b;
        }
        case ExprKind::Chain: {
            auto* c = make<keel::ast::ChainExpr>(ExprKind::Chain);
            std::vector<const keel::ast::Expr*> operands;
            for (const GenExpr& k : g.kids) {
                operands.push_back(expr(k));
            }
            std::vector<keel::ast::BinOp> ops;
            for (const int op : g.ops) {
                ops.push_back(static_cast<keel::ast::BinOp>(op));
            }
            c->operands = copy(operands);
            c->ops = copy(ops);
            c->op_spans = copy(std::vector<keel::Span>(ops.size()));
            return c;
        }
        case ExprKind::Call: {
            auto* c = make<keel::ast::CallExpr>(ExprKind::Call);
            c->callee = expr(g.kids[0]);
            std::vector<const keel::ast::Expr*> args;
            for (std::size_t i = 1; i < g.kids.size(); ++i) {
                args.push_back(expr(g.kids[i]));
            }
            c->args = copy(args);
            return c;
        }
        case ExprKind::Field: {
            auto* f = make<keel::ast::FieldExpr>(ExprKind::Field);
            f->base = expr(g.kids[0]);
            f->field = ident(g.text);
            return f;
        }
        case ExprKind::Index: {
            auto* i = make<keel::ast::IndexExpr>(ExprKind::Index);
            i->base = expr(g.kids[0]);
            i->index = expr(g.kids[1]);
            return i;
        }
        case ExprKind::Try: {
            auto* t = make<keel::ast::TryExpr>(ExprKind::Try);
            t->inner = expr(g.kids[0]);
            return t;
        }
        case ExprKind::If: {
            auto* i = make<keel::ast::IfExpr>(ExprKind::If);
            i->cond = expr(g.kids[0]);
            i->then = &keel::ast::as<keel::ast::BlockExpr>(*expr(g.kids[1]));
            i->otherwise = g.kids.size() > 2 ? expr(g.kids[2]) : nullptr;
            return i;
        }
        case ExprKind::Block: {
            auto* b = make<keel::ast::BlockExpr>(ExprKind::Block);
            std::vector<const keel::ast::Stmt*> stmts;
            for (std::size_t i = 0; i < g.stmts.size(); ++i) {
                stmts.push_back(stmt(g.stmts[i], i + 1 == g.stmts.size() && !g.has_tail));
            }
            b->stmts = copy(stmts);
            b->tail = g.has_tail ? expr(g.kids.back()) : nullptr;
            return b;
        }
        case ExprKind::Paren:
        case ExprKind::Error:
            break;
        }
        return make<keel::ast::Expr>(ExprKind::Error); // not generated
    }

    keel::Arena* arena_;
    keel::Interner* names_;
};

inline const keel::ast::Module& build(const std::vector<GenItem>& items, keel::Arena& arena,
                                      keel::Interner& names) {
    return Builder(arena, names).module(items);
}

} // namespace ast_gen
