// keel/logic.h: the public interface of keel_logic, and the only header other libraries may
// include. Responsibility: Solver-agnostic formula IR, SMT-LIB printer, canonical normalizer.
// Design: docs/architecture/08-proof-engine.md section 9 · Implemented by: KEEL-030
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace keel::logic {

// Mathematical integers, as wide as any constant the VC generator writes (2^64 and beyond).
// GCC and Clang, which Keel supports; not ISO C++, hence __extension__ and a typedef.
__extension__ typedef __int128 Int128; // NOLINT(modernize-use-using)
[[nodiscard]] std::string to_string(Int128 value);

enum class Sort : std::uint8_t { Bool, Int, Bv }; // Bv: a bit-vector of a node's `width` (KEEL-088)
[[nodiscard]] std::string_view sort_name(Sort s) noexcept; // "Bool", "Int", "BitVec"
// The SMT-LIB sort: `Bool`, `Int`, `(_ BitVec 32)`.
[[nodiscard]] std::string sort_text(Sort s, unsigned width);

// The widest bit-vector a term may be, so that every value of one fits an Int128 (KEEL-088).
inline constexpr unsigned kMaxBvWidth = 127;

enum class Op : std::uint8_t {
    True,
    False,
    Lit, // integer literal
    Var, // free variable, or a bound one inside its quantifier
    App, // uninterpreted function
    Not,
    And,
    Or,
    Implies,
    Iff,
    Ite,
    Eq,
    Distinct,
    Lt,
    Le,
    Add,
    Sub,
    Mul,
    Neg,
    Div, // SMT-LIB div: Euclidean (the remainder is never negative)
    Mod, // SMT-LIB mod: in [0, |divisor|)
    Forall,
    Exists,
    // An interpreted bit-vector function (keel-proving(7) BIT-VECTOR PROOFS, KEEL-088): `name` is
    // its SMT-LIB symbol, `bvand` or `(_ extract 7 0)`; see Logic::bv for the names it takes.
    BvApp,
};

struct Binder {
    std::string name;
    Sort sort = Sort::Int;
    std::uint16_t width = 0; // Bv: its width
    friend bool operator==(const Binder&, const Binder&) = default;
};

// One term. Immutable and hash-consed: equal terms are the same node, so compare pointers.
struct Node {
    Op op = Op::True;
    Sort sort = Sort::Bool;
    Int128 value = 0;              // Lit; a Bv literal is in [0, 2^width)
    std::uint16_t width = 0;       // Bv: the bit-vector's width, 1 to kMaxBvWidth
    std::string name;              // Var, App
    std::vector<Sort> arg_sorts;   // App: its signature, with `sort` the result
    std::vector<const Node*> kids; // operands; for a quantifier, its body then its triggers
    std::vector<Binder> binders;   // Forall, Exists
};
using Term = const Node*;

// Owns every term built through it. Terms from two tables never mix.
class Logic {
  public:
    Logic() = default;
    Logic(const Logic&) = delete;
    Logic& operator=(const Logic&) = delete;
    Logic(Logic&&) = delete; // terms point into it: it stays put
    Logic& operator=(Logic&&) = delete;
    ~Logic() = default;

    [[nodiscard]] Term truth(bool b);
    [[nodiscard]] Term lit(Int128 value);
    [[nodiscard]] Term var(std::string_view name, Sort sort);
    [[nodiscard]] Term app(std::string_view fn, std::vector<Term> args, Sort result);

    // ---- Bit-vectors (KEEL-088). Every operand of one function has the same width.
    // `value` modulo 2^width, as a literal of that width.
    [[nodiscard]] Term bv_lit(Int128 value, unsigned width);
    [[nodiscard]] Term bv_var(std::string_view name, unsigned width);
    // An SMT-LIB bit-vector function of its operands: bvand bvor bvxor bvnot bvneg bvadd bvsub
    // bvmul bvudiv bvsdiv bvurem bvsrem bvshl bvlshr bvashr, of the operands' width; or bvult
    // bvule bvslt bvsle, a Bool.
    [[nodiscard]] Term bv(std::string_view fn, std::vector<Term> args);
    // `t` at `width` bits, zero- or sign-extended; itself at its own width.
    [[nodiscard]] Term bv_extend(Term t, unsigned width, bool is_signed);
    // Bits `hi` down to `lo` of `t`.
    [[nodiscard]] Term bv_extract(Term t, unsigned hi, unsigned lo);

    [[nodiscard]] Term negate(Term a);                   // not
    [[nodiscard]] Term all(const std::vector<Term>& as); // and
    [[nodiscard]] Term any(const std::vector<Term>& as); // or
    [[nodiscard]] Term implies(Term a, Term b);
    [[nodiscard]] Term iff(Term a, Term b);
    [[nodiscard]] Term ite(Term c, Term then, Term otherwise);

    [[nodiscard]] Term eq(Term a, Term b);
    [[nodiscard]] Term distinct(std::vector<Term> as);
    [[nodiscard]] Term lt(Term a, Term b);
    [[nodiscard]] Term le(Term a, Term b);
    [[nodiscard]] Term gt(Term a, Term b) { return lt(b, a); }
    [[nodiscard]] Term ge(Term a, Term b) { return le(b, a); }

    [[nodiscard]] Term add(std::vector<Term> as);
    [[nodiscard]] Term sub(Term a, Term b);
    [[nodiscard]] Term mul(std::vector<Term> as);
    [[nodiscard]] Term neg(Term a);
    [[nodiscard]] Term div(Term a, Term b);
    [[nodiscard]] Term mod(Term a, Term b);

    [[nodiscard]] Term forall(std::vector<Binder> binders, Term body,
                              std::vector<Term> triggers = {});
    [[nodiscard]] Term exists(std::vector<Binder> binders, Term body,
                              std::vector<Term> triggers = {});

    // Without the trivial simplifications: the exact node. For the normalizer and for tests.
    [[nodiscard]] Term make(Node node);

    [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }

  private:
    std::deque<Node> nodes_;
    std::unordered_map<std::string, Term> index_; // a node's structural key -> the node
};

// What a solver is asked: is `goal` true whenever every assumption is, for all values of the
// free variables? (A solver checks `assumptions and not goal` for unsatisfiability.)
struct Query {
    std::vector<Term> assumptions{}; // NOLINT(readability-redundant-member-init): GCC's
                                     // missing-field-initializers
    Term goal = nullptr;
};

// Problems that make a query meaningless: a name used with two sorts (or a function with two
// signatures), a Bool where an Int128 is needed. Empty when the query is well formed.
[[nodiscard]] std::vector<std::string> well_formed(const Query& q);

// A self-contained SMT-LIB2 script that checks the query (sat: a counterexample exists).
[[nodiscard]] std::string to_smtlib(const Query& q);
// One term in SMT-LIB2 syntax.
[[nodiscard]] std::string to_smtlib(Term t);
// One term in Keel-like infix syntax, for people (`keel prove --explain`, KEEL-039): `a + b <= 9`,
// `!p`, `x ==> y`, `if c { a } else { b }`, `forall i: ...`. Euclidean `div` and `mod` keep those
// names (Keel's `/` truncates); the VC generator's sequence functions read as `a[i]` and `a.len`.
[[nodiscard]] std::string to_keel(Term t);

// The canonical form for hashing (section 9): free variables v0, v1, ... in order of first
// occurrence, bound ones b0, b1, ... by position, commutative operands sorted, and/or flattened
// and deduplicated. `renaming` receives the free variables' new names.
[[nodiscard]] Query normalize(Logic& logic, const Query& q,
                              std::map<std::string, std::string>* renaming = nullptr);

// A value of a term: an integer or a truth value.
struct Value {
    Sort sort = Sort::Bool;
    Int128 number = 0;  // Int128; a Bv's bits, as an unsigned number
    bool truth = false; // Bool
    friend bool operator==(const Value&, const Value&) = default;
};
using Assignment = std::map<std::string, Value>; // free variable name -> value

struct EvalOptions {
    // Quantifiers are decided by trying every integer in [lo, hi] (Bool binders: both values).
    // Without a domain, a quantifier has no value.
    std::optional<std::pair<Int128, Int128>>
        domain{}; // NOLINT(readability-redundant-member-init): GCC's missing-field-initializers
    // Uninterpreted functions: name -> its value at the given arguments. Missing: no value.
    std::map<std::string, std::map<std::vector<Int128>, Value>>
        functions{}; // NOLINT(readability-redundant-member-init): GCC's missing-field-initializers
};

// The term's value, or nothing when it cannot be computed: a variable or function without a value,
// a quantifier without a domain, an integer outside 128 bits, or division by zero (whose value
// SMT-LIB leaves to the model).
[[nodiscard]] std::optional<Value> evaluate(Term t, const Assignment& a,
                                            const EvalOptions& opts = {});

} // namespace keel::logic
