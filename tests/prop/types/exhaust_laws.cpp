// Laws of the exhaustiveness checker (KEEL-026; keel-control(7) MATCH), against brute force.
//   EXH-001  on small generated types and pattern lists, `missing` finds a witness exactly when
//            some value is matched by no pattern, and the witness it gives describes such a value
//   EXH-002  `useful` says a pattern matches a value no earlier pattern matches exactly when one
//            exists (W0004 reports the others)
#include "exhaust.h"

#include "law.h"

#include <deque>
#include <functional>
#include <optional>
#include <vector>

namespace {

using keel::types::exhaust::Int;
using keel::types::exhaust::Pat;
using keel::types::exhaust::Space;

// A value: a constructor and its fields, or an integer.
struct Value {
    std::size_t ctor = 0;
    std::vector<Value> kids;
    Int n = 0;
};

// Generated spaces live here, so their addresses stay put.
struct World {
    std::deque<Space> spaces;

    // A space of at most `depth` levels and few values: bools, enums of up to 3 constructors with
    // up to 2 fields, structs, small integer ranges, and Infinite (only `_` covers it).
    const Space* gen(int depth) {
        Space s;
        const int pick = *rc::gen::inRange(0, depth > 0 ? 5 : 3);
        if (pick == 0) { // a small integer range, maybe negative
            s.kind = Space::Kind::Ints;
            s.lo = *rc::gen::inRange(-3, 3);
            s.hi = s.lo + *rc::gen::inRange(0, 5);
        } else if (pick == 1) { // bool
            s.kind = Space::Kind::Ctors;
            s.ctors = {{}, {}};
            s.names = {"false", "true"};
        } else if (pick == 2) {
            s.kind = Space::Kind::Infinite;
        } else { // an enum or a struct over smaller spaces
            s.kind = Space::Kind::Ctors;
            s.is_struct = pick == 4;
            const int n = s.is_struct ? 1 : *rc::gen::inRange(0, 4);
            for (int c = 0; c < n; ++c) {
                std::vector<const Space*> fields;
                const int arity = *rc::gen::inRange(0, 3);
                for (int f = 0; f < arity; ++f) {
                    fields.push_back(gen(depth - 1));
                    if (s.is_struct) {
                        s.field_names.push_back("f" + std::to_string(f));
                    }
                }
                s.ctors.push_back(std::move(fields));
                s.names.push_back(s.is_struct ? "S" : "C" + std::to_string(c));
            }
        }
        spaces.push_back(std::move(s));
        return &spaces.back();
    }
};

// A pattern over `s`: mostly specific, sometimes `_`.
// NOLINTNEXTLINE(misc-no-recursion): as deep as the space
Pat pattern(const Space& s) {
    Pat p;
    if (*rc::gen::inRange(0, 4) == 0) {
        return p; // _
    }
    if (s.kind == Space::Kind::Ints) {
        p.kind = Pat::Kind::Range;
        p.lo = *rc::gen::inRange(static_cast<int>(s.lo), static_cast<int>(s.hi) + 1);
        p.hi = p.lo + *rc::gen::inRange(0, static_cast<int>(s.hi - p.lo) + 1);
        return p;
    }
    if (s.kind == Space::Kind::Infinite) {
        p.kind = Pat::Kind::Ctor; // a literal, out of an unbounded supply
        p.ctor = *rc::gen::inRange<std::size_t>(0, 3);
        return p;
    }
    if (s.ctors.empty()) {
        return p;
    }
    p.kind = Pat::Kind::Ctor;
    p.ctor = *rc::gen::inRange<std::size_t>(0, s.ctors.size());
    for (const Space* f : s.ctors[p.ctor]) {
        p.kids.push_back(pattern(*f));
    }
    return p;
}

// Every value of `s`. An Infinite space stands for its literals 0, 1, 2 and one value no literal
// names (3): enough to tell every case apart, since patterns only name literals 0 to 2.
// NOLINTNEXTLINE(misc-no-recursion)
std::vector<Value> values(const Space& s) {
    std::vector<Value> out;
    if (s.kind == Space::Kind::Ints) {
        for (Int n = s.lo; n <= s.hi; ++n) {
            out.push_back(Value{0, {}, n});
        }
        return out;
    }
    if (s.kind == Space::Kind::Infinite) {
        for (std::size_t c = 0; c < 4; ++c) {
            out.push_back(Value{c, {}, 0});
        }
        return out;
    }
    for (std::size_t c = 0; c < s.ctors.size(); ++c) {
        std::vector<Value> partial{Value{c, {}, 0}};
        for (const Space* f : s.ctors[c]) {
            std::vector<Value> next;
            for (const Value& v : partial) {
                for (const Value& fv : values(*f)) {
                    Value w = v;
                    w.kids.push_back(fv);
                    next.push_back(std::move(w));
                }
            }
            partial = std::move(next);
        }
        out.insert(out.end(), partial.begin(), partial.end());
    }
    return out;
}

// NOLINTNEXTLINE(misc-no-recursion)
bool matches(const Space& s, const Pat& p, const Value& v) {
    switch (p.kind) {
    case Pat::Kind::Any:
        return true;
    case Pat::Kind::Range:
        return p.lo <= v.n && v.n <= p.hi;
    case Pat::Kind::Ctor:
        if (p.ctor != v.ctor) {
            return false;
        }
        for (std::size_t i = 0; i < p.kids.size(); ++i) {
            if (!matches(*s.ctors[p.ctor][i], p.kids[i], v.kids[i])) {
                return false;
            }
        }
        return true;
    }
    return false;
}

bool covered(const Space& s, const std::vector<Pat>& rows, const Value& v) {
    for (const Pat& p : rows) {
        if (matches(s, p, v)) {
            return true;
        }
    }
    return false;
}

struct Case {
    World world;
    const Space* space = nullptr;
    std::vector<Pat> rows;
    std::vector<Value> all;
};

void generate(Case& c) {
    c.space = c.world.gen(2);
    c.all = values(*c.space);
    RC_PRE(c.all.size() <= 400); // keep brute force cheap
    const int n = *rc::gen::inRange(0, 6);
    for (int i = 0; i < n; ++i) {
        c.rows.push_back(pattern(*c.space));
    }
}

} // namespace

LAW("EXH-001",
    "missing() finds a witness exactly when some value is matched by no pattern, and "
    "the witness describes such a value",
    [] {
        Case c;
        generate(c);
        const std::optional<Pat> w = keel::types::exhaust::missing(*c.space, c.rows);
        bool some_uncovered = false;
        bool witness_real = false;
        for (const Value& v : c.all) {
            if (covered(*c.space, c.rows, v)) {
                continue;
            }
            some_uncovered = true;
            witness_real = witness_real || (w && matches(*c.space, *w, v));
        }
        RC_ASSERT(w.has_value() == some_uncovered);
        if (w) {
            RC_ASSERT(witness_real);
            RC_ASSERT(!keel::types::exhaust::show(*c.space, *w).empty());
        }
    });

LAW("EXH-002", "useful() says a pattern matches a value no earlier one does exactly when one does",
    [] {
        Case c;
        generate(c);
        for (std::size_t i = 0; i < c.rows.size(); ++i) {
            const std::vector<Pat> before(c.rows.begin(),
                                          c.rows.begin() + static_cast<std::ptrdiff_t>(i));
            bool brute = false;
            for (const Value& v : c.all) {
                brute = brute || (matches(*c.space, c.rows[i], v) && !covered(*c.space, before, v));
            }
            RC_ASSERT(keel::types::exhaust::useful(*c.space, before, c.rows[i]) == brute);
        }
    });
