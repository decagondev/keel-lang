// An independent model of keel-syntax(7) PRECEDENCE, for law PARSE-008. It parses a restricted
// expression language (tokens separated by spaces) with Dijkstra's shunting-yard algorithm, a
// different algorithm from the parser's precedence climbing, over a table typed in from the manual.
//
//   operand = { "-" | "!" | "*" | "&" | "&mut" } name { "?" | "[ name ]" | ". name" | "( )" } {
//   "as" type } expr    = operand { binop operand }
//
// expect() returns the grouping keel::ast::parenthesize would print, and whether P0005 is due.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace prec_oracle {

struct Op {
    int level;
    char assoc; // L left, R right, N none (P0005 when repeated), C chain
};

// keel-syntax(7) PRECEDENCE, levels 1 to 12.
inline const std::map<std::string, Op>& binary_ops() {
    static const std::map<std::string, Op> table = {
        {"<==>", {1, 'N'}}, {"==>", {2, 'R'}}, {"||", {3, 'L'}}, {"&&", {4, 'L'}},
        {"==", {5, 'C'}},   {"!=", {5, 'C'}},  {"<", {5, 'C'}},  {"<=", {5, 'C'}},
        {">", {5, 'C'}},    {">=", {5, 'C'}},  {"|", {6, 'L'}},  {"^", {7, 'L'}},
        {"&", {8, 'L'}},    {"<<", {9, 'L'}},  {">>", {9, 'L'}}, {"..", {10, 'N'}},
        {"..=", {10, 'N'}}, {"+", {11, 'L'}},  {"-", {11, 'L'}}, {"+%", {11, 'L'}},
        {"-%", {11, 'L'}},  {"*", {12, 'L'}},  {"/", {12, 'L'}}, {"%", {12, 'L'}},
        {"*%", {12, 'L'}}};
    return table;
}

struct Result {
    bool p0005 = false;
    std::string grouping;
};

inline Result expect(const std::string& text) {
    std::vector<std::string> toks;
    std::istringstream in(text);
    for (std::string t; in >> t;) {
        toks.push_back(t);
    }
    std::size_t pos = 0;
    const auto peek = [&] { return pos < toks.size() ? toks[pos] : std::string(); };

    // Operand: postfix binds tightest, then prefix, then `as` (keel-syntax(7): "read bottom-up").
    const auto operand = [&] {
        static const std::set<std::string> prefixes = {"-", "!", "*", "&", "&mut"};
        std::vector<std::string> pre;
        while (prefixes.contains(peek())) {
            pre.push_back(toks[pos++]);
        }
        std::string e = toks[pos++]; // a name
        while (true) {
            if (peek() == "?") {
                e = "(" + e + "?)", ++pos;
            } else if (peek() == "[") {
                e = "(" + e + "[" + toks[pos + 1] + "])", pos += 3;
            } else if (peek() == ".") {
                e = "(" + e + "." + toks[pos + 1] + ")", pos += 2;
            } else if (peek() == "(") {
                e = "(" + e + "())", pos += 2;
            } else {
                break;
            }
        }
        for (auto it = pre.rbegin(); it != pre.rend(); ++it) {
            e = "(" + *it + (*it == "&mut" ? " " : "") + e + ")";
        }
        while (peek() == "as") {
            e = "(" + e + " as " + toks[pos + 1] + ")", pos += 2;
        }
        return e;
    };

    // Tree nodes: leaves hold the operand text; inner nodes an operator and two children.
    constexpr std::size_t kNone = SIZE_MAX;
    struct Node {
        std::string text;
        std::string op;
        std::size_t l = kNone;
        std::size_t r = kNone;
    };
    std::vector<Node> nodes;
    std::vector<std::size_t> out;
    std::vector<std::string> ops;
    const auto reduce = [&] {
        const std::size_t r = out.back();
        out.pop_back();
        const std::size_t l = out.back();
        out.pop_back();
        nodes.push_back(Node{{}, ops.back(), l, r});
        ops.pop_back();
        out.push_back(nodes.size() - 1);
    };
    nodes.push_back(Node{operand(), {}, kNone, kNone});
    out.push_back(0);
    while (pos < toks.size()) {
        const std::string op = toks[pos++];
        const Op me = binary_ops().at(op);
        // Pop while the stacked operator binds tighter, or equally tight and we are not
        // right-assoc.
        while (!ops.empty()) {
            const Op top = binary_ops().at(ops.back());
            if (top.level > me.level || (top.level == me.level && me.assoc != 'R')) {
                reduce();
            } else {
                break;
            }
        }
        ops.push_back(op);
        nodes.push_back(Node{operand(), {}, kNone, kNone});
        out.push_back(nodes.size() - 1);
    }
    while (!ops.empty()) {
        reduce();
    }

    Result result;
    const auto is = [&](std::size_t n, std::initializer_list<const char*> which) {
        if (nodes[n].op.empty()) {
            return false;
        }
        for (const char* w : which) {
            if (nodes[n].op == w) {
                return true;
            }
        }
        return false;
    };
    const auto level = [&](std::size_t n) {
        return nodes[n].op.empty() ? 0 : binary_ops().at(nodes[n].op).level;
    };
    // P0005: <==> with a <==> or ==> operand; a range with a range operand.
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        const std::size_t i = n;
        if (is(i, {"<==>"}) &&
            (is(nodes[n].l, {"<==>", "==>"}) || is(nodes[n].r, {"<==>", "==>"}))) {
            result.p0005 = true;
        }
        if (is(i, {"..", "..="}) &&
            (is(nodes[n].l, {"..", "..="}) || is(nodes[n].r, {"..", "..="}))) {
            result.p0005 = true;
        }
    }
    // Render; a comparison whose left operand is a comparison continues that chain.
    std::function<std::string(std::size_t)> render;
    std::function<std::string(std::size_t)> chain_body = [&](std::size_t n) {
        if (level(n) == 5 && level(nodes[n].l) == 5) {
            return chain_body(nodes[n].l) + " " + nodes[n].op + " " + render(nodes[n].r);
        }
        return render(nodes[n].l) + " " + nodes[n].op + " " + render(nodes[n].r);
    };
    render = [&](std::size_t n) {
        return nodes[n].op.empty() ? nodes[n].text : "(" + chain_body(n) + ")";
    };
    result.grouping = render(out.back());
    return result;
}

} // namespace prec_oracle
