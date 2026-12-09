// Includes its own public header first, which proves the header is self-contained.
#include "keel/logic.h"

#include "keel/support.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace keel::logic {

std::string to_string(Int128 value) {
    if (value == 0) {
        return "0";
    }
    const bool negative = value < 0;
    // The magnitude of the most negative value needs the unsigned type.
    __extension__ typedef unsigned __int128 Unsigned128;
    Unsigned128 magnitude =
        negative ? -static_cast<Unsigned128>(value) : static_cast<Unsigned128>(value);
    std::string digits;
    while (magnitude != 0) {
        digits.push_back(static_cast<char>('0' + static_cast<int>(magnitude % 10)));
        magnitude /= 10;
    }
    if (negative) {
        digits.push_back('-');
    }
    std::reverse(digits.begin(), digits.end());
    return digits;
}

std::string_view sort_name(Sort s) noexcept {
    if (s == Sort::Bv) {
        return "BitVec";
    }
    return s == Sort::Bool ? "Bool" : "Int";
}

std::string sort_text(Sort s, unsigned width) {
    return s == Sort::Bv ? "(_ BitVec " + std::to_string(width) + ")" : std::string(sort_name(s));
}

// ---- Building

namespace {

// Distinct for distinct nodes: the hash-consing key.
std::string structural_key(const Node& n) {
    std::string k;
    k += std::to_string(static_cast<int>(n.op));
    k += '/';
    k += std::to_string(static_cast<int>(n.sort));
    k += '/';
    k += to_string(n.value);
    k += '/';
    k += std::to_string(n.width);
    k += '/';
    k += std::to_string(n.name.size());
    k += ':';
    k += n.name;
    for (const Sort s : n.arg_sorts) {
        k += static_cast<char>('a' + static_cast<int>(s));
    }
    k += '|';
    for (const Node* kid : n.kids) {
        k += std::to_string(reinterpret_cast<std::uintptr_t>(kid)); // NOLINT(*-reinterpret-cast)
        k += ',';
    }
    k += '|';
    for (const Binder& b : n.binders) {
        k += std::to_string(b.name.size());
        k += ':';
        k += b.name;
        k += static_cast<char>('a' + static_cast<int>(b.sort));
        k += std::to_string(b.width);
    }
    return k;
}

bool is_bool(Term t) {
    return t->sort == Sort::Bool;
}
bool is_int(Term t) {
    return t->sort == Sort::Int;
}

} // namespace

namespace {

// Can t be part of a pattern? SMT-LIB patterns are terms of functions and arithmetic: no `if`,
// no logic, no quantifier. Substituting into a quantifier that had a good trigger can put an
// `if` in it (a `/` is one), and Z3 refuses such a query (BUG-0064).
// NOLINTNEXTLINE(misc-no-recursion): as deep as the term
bool matchable(Term t) {
    switch (t->op) {
    case Op::Lit:
    case Op::Var:
    case Op::App:
    case Op::BvApp:
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Neg:
    case Op::Div:
    case Op::Mod:
        return std::all_of(t->kids.begin(), t->kids.end(), matchable);
    case Op::True:
    case Op::False:
    case Op::Not:
    case Op::And:
    case Op::Or:
    case Op::Implies:
    case Op::Iff:
    case Op::Ite:
    case Op::Eq:
    case Op::Distinct:
    case Op::Lt:
    case Op::Le:
    case Op::Forall:
    case Op::Exists:
        return false;
    }
    return false;
}

} // namespace

Term Logic::make(Node node) {
    if ((node.op == Op::Forall || node.op == Op::Exists) && node.kids.size() > 1 &&
        !std::all_of(node.kids.begin() + 1, node.kids.end(), matchable)) {
        node.kids.resize(1); // a multi-pattern is one: without it, the solver chooses
    }
    std::string key = structural_key(node);
    if (const auto it = index_.find(key); it != index_.end()) {
        return it->second;
    }
    nodes_.push_back(std::move(node));
    const Term t = &nodes_.back();
    index_.emplace(std::move(key), t);
    return t;
}

Term Logic::truth(bool b) {
    Node n;
    n.op = b ? Op::True : Op::False;
    return make(std::move(n));
}

Term Logic::lit(Int128 value) {
    Node n;
    n.op = Op::Lit;
    n.sort = Sort::Int;
    n.value = value;
    return make(std::move(n));
}

Term Logic::var(std::string_view name, Sort sort) {
    Node n;
    n.op = Op::Var;
    n.sort = sort;
    n.name = std::string(name);
    return make(std::move(n));
}

Term Logic::app(std::string_view fn, std::vector<Term> args, Sort result) {
    Node n;
    n.op = Op::App;
    n.sort = result;
    n.name = std::string(fn);
    for (const Term a : args) {
        n.arg_sorts.push_back(a->sort);
    }
    n.kids = std::move(args);
    return make(std::move(n));
}

// ---- Bit-vectors (KEEL-088)

namespace {

__extension__ typedef unsigned __int128 UInt128; // NOLINT(modernize-use-using)

UInt128 mask(unsigned width) {
    return width >= 128 ? ~UInt128{0} : (UInt128{1} << width) - 1;
}

// A width's bits read as two's complement.
Int128 signed_of(UInt128 v, unsigned width) {
    const UInt128 top = UInt128{1} << (width - 1);
    return (v & top) != 0 ? static_cast<Int128>(v) - static_cast<Int128>(UInt128{1} << width)
                          : static_cast<Int128>(v);
}

// `(_ extract h l)` gives h and l; `(_ zero_extend k)` k.
std::vector<unsigned> indices(std::string_view fn) {
    std::vector<unsigned> out;
    unsigned v = 0;
    bool in = false;
    for (const char c : fn) {
        if (c >= '0' && c <= '9') {
            v = v * 10 + static_cast<unsigned>(c - '0');
            in = true;
        } else if (in) {
            out.push_back(v);
            v = 0;
            in = false;
        }
    }
    if (in) {
        out.push_back(v);
    }
    return out;
}

bool comparison(std::string_view fn) {
    return fn == "bvult" || fn == "bvule" || fn == "bvslt" || fn == "bvsle";
}

// The width of `fn` of operands `width` bits wide.
unsigned result_width(std::string_view fn, unsigned width) {
    const std::vector<unsigned> ix = indices(fn);
    if (fn.starts_with("(_ extract") && ix.size() == 2) {
        return ix[0] - ix[1] + 1;
    }
    if ((fn.starts_with("(_ zero_extend") || fn.starts_with("(_ sign_extend")) && ix.size() == 1) {
        return width + ix[0];
    }
    return width;
}

} // namespace

// The value of a bit-vector function of operands' bits `xs`, each `width` bits wide; nothing for
// a name it does not know. Division by zero is SMT-LIB's: all ones, and the dividend for rem.
// NOLINTNEXTLINE(readability-function-cognitive-complexity): one case per function
std::optional<Value> bv_value(std::string_view fn, unsigned width, const std::vector<Int128>& xs) {
    const UInt128 m = mask(width);
    const auto u = [&](std::size_t i) { return static_cast<UInt128>(xs.at(i)) & m; };
    const auto s = [&](std::size_t i) { return signed_of(u(i), width); };
    const auto bits = [&](UInt128 v, unsigned w) {
        return Value{.sort = Sort::Bv, .number = static_cast<Int128>(v & mask(w))};
    };
    const auto truth = [](bool b) { return Value{.sort = Sort::Bool, .truth = b}; };
    const std::vector<unsigned> ix = indices(fn);
    if (fn.starts_with("(_ extract") && ix.size() == 2) {
        return bits(u(0) >> ix[1], ix[0] - ix[1] + 1);
    }
    if (fn.starts_with("(_ zero_extend") && ix.size() == 1) {
        return bits(u(0), width + ix[0]);
    }
    if (fn.starts_with("(_ sign_extend") && ix.size() == 1) {
        return bits(static_cast<UInt128>(s(0)), width + ix[0]);
    }
    if (fn == "bvnot") {
        return bits(~u(0), width);
    }
    if (fn == "bvneg") {
        return bits(UInt128{0} - u(0), width);
    }
    if (xs.size() != 2) {
        return std::nullopt;
    }
    const UInt128 a = u(0);
    const UInt128 b = u(1);
    const UInt128 shift = b >= width ? width : b;
    if (fn == "bvand") {
        return bits(a & b, width);
    }
    if (fn == "bvor") {
        return bits(a | b, width);
    }
    if (fn == "bvxor") {
        return bits(a ^ b, width);
    }
    if (fn == "bvadd") {
        return bits(a + b, width);
    }
    if (fn == "bvsub") {
        return bits(a - b, width);
    }
    if (fn == "bvmul") {
        return bits(a * b, width);
    }
    if (fn == "bvudiv") {
        return bits(b == 0 ? m : a / b, width);
    }
    if (fn == "bvurem") {
        return bits(b == 0 ? a : a % b, width);
    }
    if (fn == "bvsdiv" || fn == "bvsrem") {
        const Int128 x = s(0);
        const Int128 y = s(1);
        if (y == 0) {
            return fn == "bvsdiv" ? bits(x < 0 ? 1 : m, width) : bits(a, width);
        }
        return bits(static_cast<UInt128>(fn == "bvsdiv" ? x / y : x % y), width);
    }
    if (fn == "bvshl") {
        return bits(shift >= width ? 0 : a << shift, width);
    }
    if (fn == "bvlshr") {
        return bits(shift >= width ? 0 : a >> shift, width);
    }
    if (fn == "bvashr") {
        const Int128 x = s(0);
        if (shift >= width) {
            return bits(static_cast<UInt128>(x < 0 ? -1 : 0), width);
        }
        return bits(static_cast<UInt128>(x >> shift), width);
    }
    if (fn == "bvult") {
        return truth(a < b);
    }
    if (fn == "bvule") {
        return truth(a <= b);
    }
    if (fn == "bvslt") {
        return truth(s(0) < s(1));
    }
    if (fn == "bvsle") {
        return truth(s(0) <= s(1));
    }
    return std::nullopt;
}

Term Logic::bv_lit(Int128 value, unsigned width) {
    KEEL_ASSERT(width >= 1 && width <= kMaxBvWidth, "a bit-vector width out of range");
    Node n;
    n.op = Op::Lit;
    n.sort = Sort::Bv;
    n.width = static_cast<std::uint16_t>(width);
    n.value = static_cast<Int128>(static_cast<UInt128>(value) & mask(width));
    return make(std::move(n));
}

Term Logic::bv_var(std::string_view name, unsigned width) {
    KEEL_ASSERT(width >= 1 && width <= kMaxBvWidth, "a bit-vector width out of range");
    Node n;
    n.op = Op::Var;
    n.sort = Sort::Bv;
    n.width = static_cast<std::uint16_t>(width);
    n.name = std::string(name);
    return make(std::move(n));
}

Term Logic::bv(std::string_view fn, std::vector<Term> args) {
    KEEL_ASSERT(!args.empty(), "a bit-vector function of nothing");
    const unsigned width = args[0]->width;
    bool literals = true;
    std::vector<Int128> xs;
    for (const Term a : args) {
        KEEL_ASSERT(a->sort == Sort::Bv && a->width == width, "bit-vector operands of two widths");
        literals = literals && a->op == Op::Lit;
        xs.push_back(a->value);
    }
    if (literals) { // folded, as the Int operators fold literals
        if (const auto v = bv_value(fn, width, xs)) {
            return v->sort == Sort::Bool ? truth(v->truth)
                                         : bv_lit(v->number, result_width(fn, width));
        }
    }
    Node n;
    n.op = Op::BvApp;
    n.name = std::string(fn);
    if (comparison(fn)) {
        n.sort = Sort::Bool;
    } else {
        n.sort = Sort::Bv;
        const unsigned w = result_width(fn, width);
        KEEL_ASSERT(w >= 1 && w <= kMaxBvWidth, "a bit-vector width out of range");
        n.width = static_cast<std::uint16_t>(w);
    }
    n.kids = std::move(args);
    return make(std::move(n));
}

Term Logic::bv_extend(Term t, unsigned width, bool is_signed) {
    KEEL_ASSERT(t->sort == Sort::Bv && t->width <= width, "a bit-vector extended to fewer bits");
    if (t->width == width) {
        return t;
    }
    return bv(std::string(is_signed ? "(_ sign_extend " : "(_ zero_extend ") +
                  std::to_string(width - t->width) + ")",
              {t});
}

Term Logic::bv_extract(Term t, unsigned hi, unsigned lo) {
    KEEL_ASSERT(t->sort == Sort::Bv && lo <= hi && hi < t->width, "bits a bit-vector lacks");
    if (lo == 0 && hi + 1 == t->width) {
        return t;
    }
    return bv("(_ extract " + std::to_string(hi) + " " + std::to_string(lo) + ")", {t});
}

namespace {
Node with(Op op, Sort sort, std::vector<Term> kids) {
    Node n;
    n.op = op;
    n.sort = sort;
    n.kids = std::move(kids);
    return n;
}
} // namespace

Term Logic::negate(Term a) {
    KEEL_ASSERT(is_bool(a), "not of an Int");
    if (a->op == Op::True || a->op == Op::False) {
        return truth(a->op == Op::False);
    }
    if (a->op == Op::Not) {
        return a->kids[0];
    }
    return make(with(Op::Not, Sort::Bool, {a}));
}

Term Logic::all(const std::vector<Term>& as) {
    std::vector<Term> kept;
    for (const Term a : as) {
        KEEL_ASSERT(is_bool(a), "and of an Int");
        if (a->op == Op::False) {
            return truth(false);
        }
        if (a->op != Op::True) {
            kept.push_back(a);
        }
    }
    if (kept.empty()) {
        return truth(true);
    }
    return kept.size() == 1 ? kept[0] : make(with(Op::And, Sort::Bool, std::move(kept)));
}

Term Logic::any(const std::vector<Term>& as) {
    std::vector<Term> kept;
    for (const Term a : as) {
        KEEL_ASSERT(is_bool(a), "or of an Int");
        if (a->op == Op::True) {
            return truth(true);
        }
        if (a->op != Op::False) {
            kept.push_back(a);
        }
    }
    if (kept.empty()) {
        return truth(false);
    }
    return kept.size() == 1 ? kept[0] : make(with(Op::Or, Sort::Bool, std::move(kept)));
}

Term Logic::implies(Term a, Term b) {
    KEEL_ASSERT(is_bool(a) && is_bool(b), "=> of an Int");
    if (a->op == Op::True) {
        return b;
    }
    if (a->op == Op::False || b->op == Op::True) {
        return truth(true);
    }
    return make(with(Op::Implies, Sort::Bool, {a, b}));
}

Term Logic::iff(Term a, Term b) {
    KEEL_ASSERT(is_bool(a) && is_bool(b), "iff of an Int");
    if (a == b) {
        return truth(true);
    }
    return make(with(Op::Iff, Sort::Bool, {a, b}));
}

Term Logic::ite(Term c, Term then, Term otherwise) {
    KEEL_ASSERT(is_bool(c) && then->sort == otherwise->sort && then->width == otherwise->width,
                "ite sorts");
    if (c->op == Op::True || then == otherwise) {
        return then;
    }
    if (c->op == Op::False) {
        return otherwise;
    }
    Node n = with(Op::Ite, then->sort, {c, then, otherwise});
    n.width = then->width;
    return make(std::move(n));
}

Term Logic::eq(Term a, Term b) {
    KEEL_ASSERT(a->sort == b->sort && a->width == b->width, "= of two sorts");
    if (a == b) {
        return truth(true);
    }
    if (a->op == Op::Lit && b->op == Op::Lit) {
        return truth(a->value == b->value);
    }
    const auto constant = [](Term t) { return t->op == Op::True || t->op == Op::False; };
    if (constant(a) && constant(b)) {
        return truth(a->op == b->op);
    }
    return make(with(Op::Eq, Sort::Bool, {a, b}));
}

Term Logic::distinct(std::vector<Term> as) {
    KEEL_ASSERT(as.size() >= 2, "distinct of fewer than two");
    return make(with(Op::Distinct, Sort::Bool, std::move(as)));
}

Term Logic::lt(Term a, Term b) {
    KEEL_ASSERT(is_int(a) && is_int(b), "< of a Bool");
    if (a->op == Op::Lit && b->op == Op::Lit) {
        return truth(a->value < b->value);
    }
    if (a == b) {
        return truth(false);
    }
    return make(with(Op::Lt, Sort::Bool, {a, b}));
}

Term Logic::le(Term a, Term b) {
    KEEL_ASSERT(is_int(a) && is_int(b), "<= of a Bool");
    if (a->op == Op::Lit && b->op == Op::Lit) {
        return truth(a->value <= b->value);
    }
    if (a == b) {
        return truth(true);
    }
    return make(with(Op::Le, Sort::Bool, {a, b}));
}

Term Logic::add(std::vector<Term> as) {
    if (as.empty()) {
        return lit(0);
    }
    if (as.size() == 1) {
        return as[0];
    }
    for (const Term a : as) {
        KEEL_ASSERT(is_int(a), "+ of a Bool");
    }
    return make(with(Op::Add, Sort::Int, std::move(as)));
}

Term Logic::sub(Term a, Term b) {
    KEEL_ASSERT(is_int(a) && is_int(b), "- of a Bool");
    return make(with(Op::Sub, Sort::Int, {a, b}));
}

Term Logic::mul(std::vector<Term> as) {
    if (as.empty()) {
        return lit(1);
    }
    if (as.size() == 1) {
        return as[0];
    }
    for (const Term a : as) {
        KEEL_ASSERT(is_int(a), "* of a Bool");
    }
    return make(with(Op::Mul, Sort::Int, std::move(as)));
}

Term Logic::neg(Term a) {
    KEEL_ASSERT(is_int(a), "unary - of a Bool");
    if (a->op == Op::Lit) {
        return lit(-a->value);
    }
    return make(with(Op::Neg, Sort::Int, {a}));
}

Term Logic::div(Term a, Term b) {
    KEEL_ASSERT(is_int(a) && is_int(b), "div of a Bool");
    return make(with(Op::Div, Sort::Int, {a, b}));
}

Term Logic::mod(Term a, Term b) {
    KEEL_ASSERT(is_int(a) && is_int(b), "mod of a Bool");
    return make(with(Op::Mod, Sort::Int, {a, b}));
}

namespace {
Node quantifier(Op op, std::vector<Binder> binders, Term body, std::vector<Term> triggers) {
    Node n;
    n.op = op;
    n.sort = Sort::Bool;
    n.binders = std::move(binders);
    n.kids.push_back(body);
    n.kids.insert(n.kids.end(), triggers.begin(), triggers.end());
    return n;
}
} // namespace

Term Logic::forall(std::vector<Binder> binders, Term body, std::vector<Term> triggers) {
    KEEL_ASSERT(is_bool(body), "forall over an Int");
    if (binders.empty() || body->op == Op::True || body->op == Op::False) {
        return body;
    }
    return make(quantifier(Op::Forall, std::move(binders), body, std::move(triggers)));
}

Term Logic::exists(std::vector<Binder> binders, Term body, std::vector<Term> triggers) {
    KEEL_ASSERT(is_bool(body), "exists over an Int");
    if (binders.empty() || body->op == Op::True || body->op == Op::False) {
        return body;
    }
    return make(quantifier(Op::Exists, std::move(binders), body, std::move(triggers)));
}

// ---- Walking: free variables and functions, with quantifier scopes

namespace {

using Scope = std::vector<const Binder*>;

bool bound(const Scope& scope, const std::string& name) {
    return std::any_of(scope.begin(), scope.end(),
                       [&](const Binder* b) { return b->name == name; });
}

struct Signatures {
    std::map<std::string, std::pair<Sort, unsigned>> vars; // a Bv's width; 0 for Bool and Int
    std::map<std::string, std::pair<std::vector<Sort>, Sort>> fns;
    std::vector<std::string> problems;

    // NOLINTNEXTLINE(misc-no-recursion): terms are trees
    void walk(Term t, Scope& scope) {
        if (t->op == Op::Var && !bound(scope, t->name)) {
            const auto [it, fresh] = vars.emplace(t->name, std::pair(t->sort, t->width));
            if (!fresh && it->second != std::pair(t->sort, static_cast<unsigned>(t->width))) {
                const bool bv = it->second.first == Sort::Bv || t->sort == Sort::Bv;
                problems.push_back("`" + t->name + "` is used " +
                                   (bv ? std::string("as two sorts of bit-vector or number")
                                       : std::string("as both Bool and Int")));
            }
        }
        if (t->op == Op::App && (t->sort == Sort::Bv ||
                                 std::ranges::find(t->arg_sorts, Sort::Bv) != t->arg_sorts.end())) {
            problems.push_back("function `" + t->name + "` takes or gives a bit-vector");
        }
        if (t->op == Op::App) {
            const auto [it, fresh] = fns.emplace(t->name, std::pair(t->arg_sorts, t->sort));
            if (!fresh && it->second != std::pair(t->arg_sorts, t->sort)) {
                problems.push_back("function `" + t->name + "` is used with two signatures");
            }
        }
        const bool quant = t->op == Op::Forall || t->op == Op::Exists;
        for (const Binder& b : t->binders) {
            scope.push_back(&b);
        }
        for (const Term k : t->kids) {
            walk(k, scope);
        }
        if (quant) {
            scope.resize(scope.size() - t->binders.size());
        }
    }
};

Signatures signatures(const Query& q) {
    Signatures s;
    Scope scope;
    for (const Term a : q.assumptions) {
        s.walk(a, scope);
    }
    if (q.goal != nullptr) {
        s.walk(q.goal, scope);
    }
    for (const auto& [name, sort] : s.vars) {
        (void)sort;
        if (s.fns.contains(name)) {
            s.problems.push_back("`" + name + "` is both a variable and a function");
        }
    }
    return s;
}

} // namespace

std::vector<std::string> well_formed(const Query& q) {
    Signatures s = signatures(q);
    if (q.goal == nullptr) {
        s.problems.emplace_back("the query has no goal");
    } else if (q.goal->sort != Sort::Bool) {
        s.problems.emplace_back("the goal is an Int");
    }
    for (const Term a : q.assumptions) {
        if (a->sort != Sort::Bool) {
            s.problems.emplace_back("an assumption is an Int");
        }
    }
    return s.problems;
}

// ---- SMT-LIB2

namespace {

// A simple symbol, or |quoted| when it is not one (SMT-LIB 2.6 section 3.1).
std::string symbol(const std::string& name) {
    static constexpr std::string_view kExtra = "~!@$%^&*_-+=<>.?/";
    const bool simple = !name.empty() && (name[0] < '0' || name[0] > '9') &&
                        std::all_of(name.begin(), name.end(), [](char c) {
                            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                   (c >= '0' && c <= '9') ||
                                   kExtra.find(c) != std::string_view::npos;
                        });
    if (simple) {
        return name;
    }
    std::string quoted = "|";
    for (const char c : name) {
        if (c != '|' && c != '\\') { // the two characters a quoted symbol cannot hold
            quoted += c;
        }
    }
    return quoted + "|";
}

std::string_view op_name(Op op) {
    switch (op) {
    case Op::Not:
        return "not";
    case Op::And:
        return "and";
    case Op::Or:
        return "or";
    case Op::Implies:
        return "=>";
    case Op::Iff:
        return "=";
    case Op::Ite:
        return "ite";
    case Op::Eq:
        return "=";
    case Op::Distinct:
        return "distinct";
    case Op::Lt:
        return "<";
    case Op::Le:
        return "<=";
    case Op::Add:
        return "+";
    case Op::Sub:
        return "-";
    case Op::Mul:
        return "*";
    case Op::Neg:
        return "-";
    case Op::Div:
        return "div";
    case Op::Mod:
        return "mod";
    case Op::Forall:
        return "forall";
    case Op::Exists:
        return "exists";
    case Op::BvApp:
    case Op::True:
    case Op::False:
    case Op::Lit:
    case Op::Var:
    case Op::App:
        return "";
    }
    return "";
}

void print(Term t, std::string& out);

// `(head k1 k2 ...)`.
// NOLINTNEXTLINE(misc-no-recursion): terms are trees
void print_application(const std::string& head, const std::vector<Term>& kids, std::string& out) {
    out += "(" + head;
    for (const Term k : kids) {
        out += ' ';
        print(k, out);
    }
    out += ')';
}

// NOLINTNEXTLINE(misc-no-recursion): terms are trees
void print(Term t, std::string& out) {
    switch (t->op) {
    case Op::True:
        out += "true";
        return;
    case Op::False:
        out += "false";
        return;
    case Op::Lit:
        if (t->sort == Sort::Bv) {
            out += "(_ bv" + to_string(t->value) + " " + std::to_string(t->width) + ")";
            return;
        }
        out += t->value < 0 ? "(- " + to_string(-t->value) + ")" : to_string(t->value);
        return;
    case Op::BvApp:
        print_application(t->name, t->kids, out);
        return;
    case Op::Var:
        out += symbol(t->name);
        return;
    case Op::App:
        if (t->kids.empty()) {
            out += symbol(t->name);
            return;
        }
        print_application(symbol(t->name), t->kids, out);
        return;
    case Op::Forall:
    case Op::Exists: {
        out += "(" + std::string(op_name(t->op)) + " (";
        for (std::size_t i = 0; i < t->binders.size(); ++i) {
            out += (i == 0 ? "(" : " (") + symbol(t->binders[i].name) + " " +
                   sort_text(t->binders[i].sort, t->binders[i].width) + ")";
        }
        out += ") ";
        if (t->kids.size() > 1) { // (! body :pattern (triggers))
            out += "(! ";
            print(t->kids[0], out);
            out += " :pattern (";
            for (std::size_t i = 1; i < t->kids.size(); ++i) {
                out += i == 1 ? "" : " ";
                print(t->kids[i], out);
            }
            out += "))";
        } else {
            print(t->kids[0], out);
        }
        out += ')';
        return;
    }
    case Op::Not:
    case Op::And:
    case Op::Or:
    case Op::Implies:
    case Op::Iff:
    case Op::Ite:
    case Op::Eq:
    case Op::Distinct:
    case Op::Lt:
    case Op::Le:
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Neg:
    case Op::Div:
    case Op::Mod:
        out += "(" + std::string(op_name(t->op));
        for (const Term k : t->kids) {
            out += ' ';
            print(k, out);
        }
        out += ')';
        return;
    }
}

} // namespace

std::string to_smtlib(Term t) {
    std::string out;
    print(t, out);
    return out;
}

namespace {

// x when t is |x| as the VC generator writes it: ite(0 <= x, x, -x).
Term abs_of(Term t) {
    if (t->op != Op::Ite || t->kids[0]->op != Op::Le || t->kids[2]->op != Op::Neg) {
        return nullptr;
    }
    const Term c = t->kids[0];
    const Term x = t->kids[1];
    const bool zero = c->kids[0]->op == Op::Lit && c->kids[0]->value == 0;
    return zero && c->kids[1] == x && t->kids[2]->kids[0] == x ? x : nullptr;
}

// Keel's truncating a / b as the VC generator encodes it with Euclidean div:
// ite(<signs agree>, div(|a|, |b|), -div(|a|, |b|)), where |b| is folded for a literal. Sets a, b.
bool truncating(Term t, Term& a, Term& b) {
    if (t->op != Op::Ite || t->kids[1]->op != Op::Div || t->kids[2]->op != Op::Neg ||
        t->kids[2]->kids[0] != t->kids[1]) {
        return false;
    }
    const Term q = t->kids[1];
    a = abs_of(q->kids[0]);
    const Term bb = abs_of(q->kids[1]);
    b = bb != nullptr ? bb : q->kids[1];
    const bool literal = bb == nullptr && b->op == Op::Lit && b->value > 0;
    return a != nullptr && (bb != nullptr || literal) && t->kids[0]->op == Op::Iff;
}

// Binding strength in to_keel: higher binds tighter.
int strength(Term t) {
    Term a = nullptr;
    Term b = nullptr;
    if (truncating(t, a, b)) {
        return 6; // printed as a / b
    }
    switch (t->op) {
    case Op::Implies:
    case Op::Iff:
        return 1;
    case Op::Or:
        return 2;
    case Op::And:
        return 3;
    case Op::Eq:
    case Op::Distinct:
    case Op::Lt:
    case Op::Le:
        return 4;
    case Op::Add:
    case Op::Sub:
        return 5;
    case Op::Mul:
    case Op::Div:
    case Op::Mod:
        return 6;
    case Op::Not:
    case Op::Neg:
        return 7;
    case Op::Forall:
    case Op::Exists:
    case Op::Ite:
        return 0; // extends as far as it can: parenthesized inside anything
    case Op::True:
    case Op::False:
    case Op::Lit:
    case Op::Var:
    case Op::App:
    case Op::BvApp: // printed whole: an operator in parentheses, or a call
        return 8;
    }
    return 8;
}

// NOLINTNEXTLINE(misc-no-recursion)
std::string keel(Term t);

// `k` as an operand of an operator of strength `outer`: parenthesized when it binds less tightly
// (or as tightly, on the right of a non-associative operator).
// NOLINTNEXTLINE(misc-no-recursion)
std::string operand(Term k, int outer, bool tie_needs_parens) {
    const int inner = strength(k);
    const bool wrap = inner < outer || (inner == outer && tie_needs_parens);
    return wrap ? "(" + keel(k) + ")" : keel(k);
}

// NOLINTNEXTLINE(misc-no-recursion)
std::string joined(Term t, std::string_view sym, bool associative) {
    const int s = strength(t);
    // a comparison's operand of the same strength always needs parentheses (`(a < b) == c`), and
    // so does a non-associative operator's right one (`a - (b - c)`)
    const bool comparison = s == 4;
    std::string out;
    for (std::size_t i = 0; i < t->kids.size(); ++i) {
        if (i > 0) {
            out += " " + std::string(sym) + " ";
        }
        out += operand(t->kids[i], s, comparison || (!associative && i > 0));
    }
    return out;
}

// A bit-vector function as Keel writes it: `(a & b)`, `(a <s b)`; an extension is its operand,
// whose value it keeps; an extract `bits(x, 7, 0)`.
// NOLINTNEXTLINE(misc-no-recursion)
std::string bv_keel(Term t) {
    static const std::map<std::string, std::string, std::less<>> symbols = {
        {"bvand", "&"},  {"bvor", "|"},    {"bvxor", "^"},   {"bvadd", "+"},  {"bvsub", "-"},
        {"bvmul", "*"},  {"bvudiv", "/"},  {"bvsdiv", "/"},  {"bvurem", "%"}, {"bvsrem", "%"},
        {"bvshl", "<<"}, {"bvlshr", ">>"}, {"bvashr", ">>"}, {"bvult", "<"},  {"bvule", "<="},
        {"bvslt", "<"},  {"bvsle", "<="}};
    if (t->name == "bvnot" || t->name == "bvneg") {
        return std::string(t->name == "bvnot" ? "!" : "-") + operand(t->kids[0], 7, false);
    }
    if (t->name.starts_with("(_ zero_extend") || t->name.starts_with("(_ sign_extend")) {
        return keel(t->kids[0]);
    }
    if (t->name.starts_with("(_ extract")) {
        const std::vector<unsigned> ix = indices(t->name);
        return "bits(" + keel(t->kids[0]) + ", " + std::to_string(ix.at(0)) + ", " +
               std::to_string(ix.at(1)) + ")";
    }
    const auto it = symbols.find(t->name);
    if (it == symbols.end() || t->kids.size() != 2) {
        return t->name + "(...)";
    }
    return "(" + keel(t->kids[0]) + " " + it->second + " " + keel(t->kids[1]) + ")";
}

// NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
std::string keel(Term t) {
    switch (t->op) {
    case Op::True:
        return "true";
    case Op::False:
        return "false";
    case Op::Lit:
        return to_string(t->value);
    case Op::Var:
        return t->name;
    case Op::BvApp:
        return bv_keel(t);
    case Op::App: {
        if ((t->name == "%at" || t->name == "%atb") && t->kids.size() == 2) {
            return operand(t->kids[0], 8, false) + "[" + keel(t->kids[1]) + "]";
        }
        if (t->name == "%len" && t->kids.size() == 1) {
            return operand(t->kids[0], 8, false) + ".len";
        }
        std::string out = t->name + "(";
        for (std::size_t i = 0; i < t->kids.size(); ++i) {
            out += (i == 0 ? "" : ", ") + keel(t->kids[i]);
        }
        return out + ")";
    }
    case Op::Not:
        return "!" + operand(t->kids[0], 7, false);
    case Op::Neg:
        return "-" + operand(t->kids[0], 7, false);
    case Op::And:
        return joined(t, "&&", true);
    case Op::Or:
        return joined(t, "||", true);
    case Op::Implies:
        return operand(t->kids[0], 1, true) + " ==> " + operand(t->kids[1], 1, true);
    case Op::Iff:
        return operand(t->kids[0], 1, true) + " <==> " + operand(t->kids[1], 1, true);
    case Op::Eq:
        return joined(t, "==", false);
    case Op::Distinct:
        return joined(t, "!=", false);
    case Op::Lt:
        return joined(t, "<", false);
    case Op::Le:
        return joined(t, "<=", false);
    case Op::Add:
        return joined(t, "+", true);
    case Op::Sub:
        return joined(t, "-", false);
    case Op::Mul:
        return joined(t, "*", true);
    case Op::Div:
        return joined(t, "div", false);
    case Op::Mod:
        return joined(t, "mod", false);
    case Op::Ite: {
        Term a = nullptr;
        Term b = nullptr;
        if (truncating(t, a, b)) {
            return operand(a, 6, false) + " / " + operand(b, 6, true);
        }
        if (const Term x = abs_of(t); x != nullptr) {
            return "abs(" + keel(x) + ")";
        }
        return "if " + keel(t->kids[0]) + " { " + keel(t->kids[1]) + " } else { " +
               keel(t->kids[2]) + " }";
    }
    case Op::Forall:
    case Op::Exists: {
        std::string out = t->op == Op::Forall ? "forall " : "exists ";
        for (std::size_t i = 0; i < t->binders.size(); ++i) {
            out += (i == 0 ? "" : ", ") + t->binders[i].name;
        }
        return out + ": " + keel(t->kids[0]);
    }
    }
    return "?";
}

} // namespace

std::string to_keel(Term t) {
    return keel(t);
}

std::string to_smtlib(const Query& q) {
    const Signatures s = signatures(q);
    std::string out = "(set-logic ALL)\n";
    for (const auto& [name, sort] : s.vars) {
        out += "(declare-fun " + symbol(name) + " () " + sort_text(sort.first, sort.second) + ")\n";
    }
    for (const auto& [name, sig] : s.fns) {
        out += "(declare-fun " + symbol(name) + " (";
        for (std::size_t i = 0; i < sig.first.size(); ++i) {
            out += (i == 0 ? "" : " ") + std::string(sort_name(sig.first[i]));
        }
        out += ") " + std::string(sort_name(sig.second)) + ")\n";
    }
    for (const Term a : q.assumptions) {
        out += "(assert " + to_smtlib(a) + ")\n";
    }
    out += "(assert (not " + to_smtlib(q.goal) + "))\n(check-sat)\n";
    return out;
}

// ---- Normalization

namespace {

bool commutative(Op op) {
    return op == Op::And || op == Op::Or || op == Op::Add || op == Op::Mul || op == Op::Eq ||
           op == Op::Iff || op == Op::Distinct;
}

class Normalizer {
  public:
    explicit Normalizer(Logic& logic) : l_(&logic) {}

    // Pass 1: flatten and/or and sort commutative operands by a key that ignores every name, so
    // the order cannot depend on what variables are called.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term order(Term t) {
        if (t->kids.empty()) {
            return t;
        }
        Node n = *t;
        n.kids.clear();
        const bool junction = t->op == Op::And || t->op == Op::Or;
        const auto keep = [&](Term o) { // and/or: an operand twice is the same operand (same node)
            if (!junction || std::find(n.kids.begin(), n.kids.end(), o) == n.kids.end()) {
                n.kids.push_back(o);
            }
        };
        for (const Term k : t->kids) {
            const Term o = order(k);
            if (junction && o->op == t->op) {
                for (const Term inner : o->kids) { // flatten
                    keep(inner);
                }
            } else {
                keep(o);
            }
        }
        if (junction && n.kids.size() == 1) {
            return n.kids[0];
        }
        if (commutative(t->op)) {
            std::stable_sort(n.kids.begin(), n.kids.end(),
                             [this](Term a, Term b) { return key(a) < key(b); });
        }
        return l_->make(std::move(n));
    }

    // The shape of a term with every variable name forgotten: free variables are their sort,
    // bound ones their distance to the binder (de Bruijn), functions keep their names.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string key(Term t) {
        if (const auto it = keys_.find(t); it != keys_.end()) {
            return it->second;
        }
        Scope scope;
        std::string k = key(t, scope);
        keys_.emplace(t, k);
        return k;
    }

    // Pass 2: names by first occurrence. The order is already fixed, so renaming keeps it.
    // NOLINTNEXTLINE(misc-no-recursion)
    Term rename(Term t, std::vector<std::pair<std::string, std::string>>& bound_names) {
        if (t->op == Op::Var) {
            const auto hit = std::find_if(bound_names.rbegin(), bound_names.rend(),
                                          [&](const auto& b) { return b.first == t->name; });
            if (hit != bound_names.rend()) {
                return named(t, hit->second);
            }
            auto [it, fresh] = free_.emplace(t->name, "");
            if (fresh) {
                it->second = "v" + std::to_string(free_.size() - 1);
            }
            return named(t, it->second);
        }
        if (t->kids.empty()) {
            return t;
        }
        Node n = *t;
        n.kids.clear();
        for (Binder& b : n.binders) {
            const std::string fresh = "b" + std::to_string(next_bound_++);
            bound_names.emplace_back(b.name, fresh);
            b.name = fresh;
        }
        for (const Term k : t->kids) {
            n.kids.push_back(rename(k, bound_names));
        }
        bound_names.resize(bound_names.size() - t->binders.size());
        return l_->make(std::move(n));
    }

    [[nodiscard]] const std::map<std::string, std::string>& renaming() const { return free_; }

  private:
    // The variable `t` (of its sort and width) called `name`.
    Term named(Term t, const std::string& name) {
        return t->sort == Sort::Bv ? l_->bv_var(name, t->width) : l_->var(name, t->sort);
    }

    std::map<std::string, std::string> free_;
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string key(Term t, Scope& scope) {
        std::string k = "(" + std::to_string(static_cast<int>(t->op));
        if (t->op == Op::Lit) {
            k += " " + to_string(t->value) + ":" + std::to_string(t->width);
        } else if (t->op == Op::Var) {
            std::size_t depth = 0;
            bool found = false;
            for (auto it = scope.rbegin(); it != scope.rend(); ++it, ++depth) {
                if ((*it)->name == t->name) {
                    found = true;
                    break;
                }
            }
            k += found ? " B" + std::to_string(depth) : " F" + sort_text(t->sort, t->width);
        } else if (t->op == Op::App || t->op == Op::BvApp) {
            k += " " + t->name;
        }
        for (const Binder& b : t->binders) {
            k += " :" + sort_text(b.sort, b.width);
            scope.push_back(&b);
        }
        for (const Term c : t->kids) {
            k += " " + key(c, scope);
        }
        scope.resize(scope.size() - t->binders.size());
        return k + ")";
    }

    Logic* l_;
    std::map<Term, std::string> keys_;
    std::size_t next_bound_ = 0;
};

} // namespace

Query normalize(Logic& logic, const Query& q, std::map<std::string, std::string>* renaming) {
    Normalizer n(logic);
    std::vector<Term> assumptions;
    for (const Term a : q.assumptions) {
        const Term o = n.order(a);
        if (std::find(assumptions.begin(), assumptions.end(), o) == assumptions.end()) {
            assumptions.push_back(o);
        }
    }
    std::stable_sort(assumptions.begin(), assumptions.end(),
                     [&](Term a, Term b) { return n.key(a) < n.key(b); });
    const Term goal = n.order(q.goal);
    Query out;
    std::vector<std::pair<std::string, std::string>> bound;
    for (const Term a : assumptions) {
        out.assumptions.push_back(n.rename(a, bound));
    }
    out.goal = n.rename(goal, bound);
    if (renaming != nullptr) {
        *renaming = n.renaming();
    }
    return out;
}

// ---- Evaluation

namespace {

class Evaluator {
  public:
    Evaluator(Assignment a, const EvalOptions& o) : env_(std::move(a)), opts_(&o) {}

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    std::optional<Value> eval(Term t) {
        switch (t->op) {
        case Op::True:
            return boolean(true);
        case Op::False:
            return boolean(false);
        case Op::Lit:
            return t->sort == Sort::Bv ? Value{.sort = Sort::Bv, .number = t->value}
                                       : integer(t->value);
        case Op::BvApp: {
            std::vector<Int128> xs;
            for (const Term k : t->kids) {
                const auto v = eval(k);
                if (!v || v->sort != Sort::Bv) {
                    return std::nullopt;
                }
                xs.push_back(v->number);
            }
            return bv_value(t->name, t->kids.at(0)->width, xs);
        }
        case Op::Var: {
            const auto it = env_.find(t->name);
            if (it == env_.end() || it->second.sort != t->sort) {
                return std::nullopt;
            }
            return it->second;
        }
        case Op::App:
            return apply(t);
        case Op::Not: {
            const auto a = eval(t->kids[0]);
            return a ? boolean(!a->truth) : a;
        }
        case Op::And:
        case Op::Or: {
            const bool is_and = t->op == Op::And;
            bool unknown = false;
            for (const Term k : t->kids) {
                const auto v = eval(k);
                if (!v) {
                    unknown = true;
                } else if (v->truth != is_and) {
                    return boolean(!is_and); // decided by this operand alone
                }
            }
            return unknown ? std::nullopt : std::optional(boolean(is_and));
        }
        case Op::Implies: {
            const auto a = eval(t->kids[0]);
            const auto b = eval(t->kids[1]);
            if ((a && !a->truth) || (b && b->truth)) {
                return boolean(true);
            }
            return a && b ? std::optional(boolean(false)) : std::nullopt;
        }
        case Op::Iff:
        case Op::Eq: {
            const auto a = eval(t->kids[0]);
            const auto b = eval(t->kids[1]);
            return a && b ? std::optional(boolean(*a == *b)) : std::nullopt;
        }
        case Op::Distinct: {
            std::vector<Value> vs;
            for (const Term k : t->kids) {
                const auto v = eval(k);
                if (!v) {
                    return std::nullopt;
                }
                if (std::find(vs.begin(), vs.end(), *v) != vs.end()) {
                    return boolean(false);
                }
                vs.push_back(*v);
            }
            return boolean(true);
        }
        case Op::Ite: {
            const auto c = eval(t->kids[0]);
            return c ? eval(t->kids[c->truth ? 1 : 2]) : c;
        }
        case Op::Lt:
        case Op::Le: {
            const auto a = eval(t->kids[0]);
            const auto b = eval(t->kids[1]);
            if (!a || !b) {
                return std::nullopt;
            }
            return boolean(t->op == Op::Lt ? a->number < b->number : a->number <= b->number);
        }
        case Op::Add:
        case Op::Mul:
        case Op::Sub:
        case Op::Neg:
        case Op::Div:
        case Op::Mod:
            return arithmetic(t);
        case Op::Forall:
        case Op::Exists:
            return quantifier(t);
        }
        return std::nullopt;
    }

  private:
    static Value boolean(bool b) { return Value{.sort = Sort::Bool, .truth = b}; }
    static Value integer(Int128 i) { return Value{.sort = Sort::Int, .number = i}; }

    // SMT-LIB div and mod: a = b * q + r with 0 <= r < |b|. Division by zero has no value.
    static std::optional<Value> euclid(Op op, Int128 a, Int128 b) {
        if (b == 0 || (b == -1 && a == std::numeric_limits<Int128>::min())) {
            return std::nullopt;
        }
        Int128 rem = a % b; // C truncates; SMT-LIB's remainder is never negative
        if (rem < 0) {
            rem += b < 0 ? -b : b;
        }
        return integer(op == Op::Mod ? rem : (a - rem) / b);
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::optional<Value> arithmetic(Term t) {
        std::vector<Int128> xs;
        xs.reserve(t->kids.size());
        for (const Term k : t->kids) {
            const auto v = eval(k);
            if (!v) {
                return std::nullopt;
            }
            xs.push_back(v->number);
        }
        Int128 r = 0;
        if (t->op == Op::Neg) {
            if (__builtin_sub_overflow(Int128{0}, xs[0], &r)) {
                return std::nullopt;
            }
            return integer(r);
        }
        if (t->op == Op::Div || t->op == Op::Mod) {
            return euclid(t->op, xs[0], xs[1]);
        }
        r = t->op == Op::Mul ? 1 : xs[0];
        for (std::size_t i = t->op == Op::Mul ? 0 : 1; i < xs.size(); ++i) {
            bool overflow = false;
            if (t->op == Op::Add) {
                overflow = __builtin_add_overflow(r, xs[i], &r);
            } else if (t->op == Op::Sub) {
                overflow = __builtin_sub_overflow(r, xs[i], &r);
            } else {
                overflow = __builtin_mul_overflow(r, xs[i], &r);
            }
            if (overflow) {
                return std::nullopt;
            }
        }
        return integer(r);
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::optional<Value> apply(Term t) {
        const auto fn = opts_->functions.find(t->name);
        if (fn == opts_->functions.end()) {
            return std::nullopt;
        }
        std::vector<Int128> args;
        for (const Term k : t->kids) {
            const auto v = eval(k);
            if (!v) {
                return std::nullopt;
            }
            args.push_back(v->sort == Sort::Bool ? Int128{v->truth ? 1 : 0} : v->number);
        }
        const auto at = fn->second.find(args);
        if (at == fn->second.end()) {
            return std::nullopt;
        }
        return at->second;
    }

    // The next combination of binder values, counting over the domain; false after the last.
    [[nodiscard]] static bool next(std::vector<Value>& vals, std::pair<Int128, Int128> domain) {
        for (Value& x : vals) {
            if (x.sort == Sort::Bool && !x.truth) {
                x.truth = true;
                return true;
            }
            if (x.sort != Sort::Bool && x.number < domain.second) {
                ++x.number;
                return true;
            }
            x = x.sort == Sort::Bool ? boolean(false) : integer(domain.first);
        }
        return false;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::optional<Value> quantifier(Term t) {
        if (!opts_->domain) {
            return std::nullopt;
        }
        const bool all = t->op == Op::Forall;
        bool unknown = false;
        const auto saved = env_;
        // Every combination of binder values, as a counter over the domain.
        std::vector<Value> vals;
        vals.reserve(t->binders.size());
        for (const Binder& b : t->binders) {
            vals.push_back(b.sort == Sort::Bool ? boolean(false) : integer(opts_->domain->first));
        }
        while (true) {
            for (std::size_t i = 0; i < t->binders.size(); ++i) {
                env_[t->binders[i].name] = vals[i];
            }
            const auto v = eval(t->kids[0]);
            if (!v) {
                unknown = true;
            } else if (v->truth != all) {
                env_ = saved;
                return boolean(!all);
            }
            if (!next(vals, *opts_->domain)) {
                break;
            }
        }
        env_ = saved;
        return unknown ? std::nullopt : std::optional(boolean(all));
    }

    Assignment env_;
    const EvalOptions* opts_;
};

} // namespace

std::optional<Value> evaluate(Term t, const Assignment& a, const EvalOptions& opts) {
    return Evaluator(a, opts).eval(t);
}

} // namespace keel::logic
