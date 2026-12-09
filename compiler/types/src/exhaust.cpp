// Usefulness over a pattern matrix (exhaust.h). A matrix is a list of rows; each row is a vector of
// patterns, one per column, and each column has a Space. Specializing by a constructor keeps the
// rows whose first pattern can match it, replacing that pattern by its fields; integer columns are
// split into pieces at every boundary the column's ranges use, and each piece behaves as one
// constructor. Recursion is bounded by the depth of the types (a type never contains itself).
#include "exhaust.h"

#include <algorithm>
#include <set>
#include <utility>

namespace keel::types::exhaust {
namespace {

using Row = std::vector<Pat>;
using Cols = std::vector<const Space*>;

Pat any() {
    return Pat{};
}

std::size_t arity(const Space& s, std::size_t ctor) {
    return s.kind == Space::Kind::Ctors ? s.ctors[ctor].size() : 0;
}

Cols fields_then(const Space& s, std::size_t ctor, const Cols& rest) {
    Cols out;
    if (s.kind == Space::Kind::Ctors) {
        out = s.ctors[ctor];
    }
    out.insert(out.end(), rest.begin() + 1, rest.end());
    return out;
}

// The row specialized by constructor `ctor` of the head space, or nothing if it cannot match it.
std::optional<Row> by_ctor(const Space& s, std::size_t ctor, const Row& row) {
    const Pat& head = row.front();
    Row out;
    if (head.kind == Pat::Kind::Any) {
        out.assign(arity(s, ctor), any());
    } else if (head.kind == Pat::Kind::Ctor && head.ctor == ctor) {
        out = head.kids;
    } else {
        return std::nullopt;
    }
    out.insert(out.end(), row.begin() + 1, row.end());
    return out;
}

// The row specialized by the integer piece lo..=hi (which lies wholly inside or outside each
// range the column uses), or nothing if it cannot match it.
std::optional<Row> by_piece(Int lo, Int hi, const Row& row) {
    const Pat& head = row.front();
    if (head.kind == Pat::Kind::Range && (lo < head.lo || hi > head.hi)) {
        return std::nullopt;
    }
    return Row(row.begin() + 1, row.end());
}

// The pieces of lo..=hi cut at every boundary of the ranges in the head column of `rows` (and of
// `extra`, when given): consecutive, disjoint, together lo..=hi.
std::vector<std::pair<Int, Int>> pieces(Int lo, Int hi, const std::vector<Row>& rows,
                                        const Pat* extra) {
    std::set<Int> starts{lo};
    const auto cut = [&](const Pat& p) {
        if (p.kind != Pat::Kind::Range) {
            return;
        }
        if (p.lo > lo && p.lo <= hi) {
            starts.insert(p.lo);
        }
        if (p.hi >= lo && p.hi < hi) {
            starts.insert(p.hi + 1);
        }
    };
    for (const Row& r : rows) {
        cut(r.front());
    }
    if (extra != nullptr) {
        cut(*extra);
    }
    std::vector<std::pair<Int, Int>> out;
    for (auto it = starts.begin(); it != starts.end(); ++it) {
        const auto next = std::next(it);
        out.emplace_back(*it, next == starts.end() ? hi : *next - 1);
    }
    return out;
}

// NOLINTBEGIN(misc-no-recursion): as deep as the types, which never contain themselves

// Does the space have a value? (An enum with no variants, or a constructor with such a field,
// has none.)
bool inhabited(const Space& s) {
    if (s.kind == Space::Kind::Ints) {
        return s.lo <= s.hi;
    }
    if (s.kind == Space::Kind::Infinite) {
        return true;
    }
    for (const std::vector<const Space*>& fields : s.ctors) {
        if (std::all_of(fields.begin(), fields.end(),
                        [](const Space* f) { return inhabited(*f); })) {
            return true;
        }
    }
    return false;
}
bool inhabited_ctor(const Space& s, std::size_t c) {
    return std::all_of(s.ctors[c].begin(), s.ctors[c].end(),
                       [](const Space* f) { return inhabited(*f); });
}

Row with_head(Pat head, Row tail) {
    tail.insert(tail.begin(), std::move(head));
    return tail;
}

// The rows that match anything in the head column, without it: the "default matrix".
std::vector<Row> defaults(const std::vector<Row>& rows) {
    std::vector<Row> rest;
    for (const Row& r : rows) {
        if (r.front().kind == Pat::Kind::Any) {
            rest.emplace_back(r.begin() + 1, r.end());
        }
    }
    return rest;
}

std::vector<Row> special_ctor(const Space& s, std::size_t c, const std::vector<Row>& rows) {
    std::vector<Row> out;
    for (const Row& r : rows) {
        if (std::optional<Row> sr = by_ctor(s, c, r)) {
            out.push_back(std::move(*sr));
        }
    }
    return out;
}

std::vector<Row> special_piece(Int lo, Int hi, const std::vector<Row>& rows) {
    std::vector<Row> out;
    for (const Row& r : rows) {
        if (std::optional<Row> sr = by_piece(lo, hi, r)) {
            out.push_back(std::move(*sr));
        }
    }
    return out;
}

Pat ctor_pat(std::size_t c, std::vector<Pat> kids) {
    Pat p;
    p.kind = Pat::Kind::Ctor;
    p.ctor = c;
    p.kids = std::move(kids);
    return p;
}

std::optional<Row> missing_rows(const Cols& cols, const std::vector<Row>& rows);

// A head column of constructors. A constructor without values needs no row, so it counts as
// named; when one with values is named by no row, it is the witness, if the rows that match
// anything leave something uncovered.
std::optional<Row> missing_ctors(const Space& s, const Cols& cols, const std::vector<Row>& rows) {
    std::vector<bool> used(s.ctors.size(), false);
    for (std::size_t c = 0; c < s.ctors.size(); ++c) {
        used[c] = !inhabited_ctor(s, c);
    }
    for (const Row& r : rows) {
        if (r.front().kind == Pat::Kind::Ctor) {
            used[r.front().ctor] = true;
        }
    }
    const auto unused = std::find(used.begin(), used.end(), false);
    if (unused != used.end()) {
        std::optional<Row> w = missing_rows(Cols(cols.begin() + 1, cols.end()), defaults(rows));
        if (!w) {
            return std::nullopt;
        }
        const auto c = static_cast<std::size_t>(unused - used.begin());
        return with_head(ctor_pat(c, std::vector<Pat>(arity(s, c), any())), std::move(*w));
    }
    for (std::size_t c = 0; c < s.ctors.size(); ++c) {
        if (std::optional<Row> w =
                missing_rows(fields_then(s, c, cols), special_ctor(s, c, rows))) {
            const auto n = static_cast<std::ptrdiff_t>(arity(s, c));
            return with_head(ctor_pat(c, std::vector<Pat>(w->begin(), w->begin() + n)),
                             Row(w->begin() + n, w->end()));
        }
    }
    return std::nullopt;
}

// A head column of integers: each piece between the boundaries the rows use, in turn.
std::optional<Row> missing_ints(const Space& s, const Cols& cols, const std::vector<Row>& rows) {
    for (const auto& [lo, hi] : pieces(s.lo, s.hi, rows, nullptr)) {
        if (std::optional<Row> w =
                missing_rows(Cols(cols.begin() + 1, cols.end()), special_piece(lo, hi, rows))) {
            Pat head;
            head.kind = Pat::Kind::Range;
            head.lo = lo;
            head.hi = hi;
            return with_head(std::move(head), std::move(*w));
        }
    }
    return std::nullopt;
}

// A vector of values (one per column) no row matches; nothing if the rows cover all.
std::optional<Row> missing_rows(const Cols& cols, const std::vector<Row>& rows) {
    if (cols.empty()) {
        return rows.empty() ? std::optional<Row>(Row{}) : std::nullopt;
    }
    const Space& s = *cols.front();
    if (s.kind == Space::Kind::Ctors) {
        return missing_ctors(s, cols, rows);
    }
    if (s.kind == Space::Kind::Ints) {
        return missing_ints(s, cols, rows);
    }
    // Infinite: only rows that match anything here can cover it.
    if (std::optional<Row> w = missing_rows(Cols(cols.begin() + 1, cols.end()), defaults(rows))) {
        return with_head(any(), std::move(*w));
    }
    return std::nullopt;
}

bool useful_row(const Cols& cols, const std::vector<Row>& rows, const Row& q);

bool useful_ctors(const Space& s, const Cols& cols, const std::vector<Row>& rows, const Row& q) {
    const auto try_ctor = [&](std::size_t c) {
        const std::optional<Row> sq = by_ctor(s, c, q);
        return sq && useful_row(fields_then(s, c, cols), special_ctor(s, c, rows), *sq);
    };
    if (q.front().kind == Pat::Kind::Ctor) {
        return try_ctor(q.front().ctor);
    }
    for (std::size_t c = 0; c < s.ctors.size(); ++c) {
        if (try_ctor(c)) {
            return true;
        }
    }
    return false;
}

bool useful_ints(const Space& s, const Cols& cols, const std::vector<Row>& rows, const Row& q) {
    const Pat& head = q.front();
    const Int lo = head.kind == Pat::Kind::Range ? head.lo : s.lo;
    const Int hi = head.kind == Pat::Kind::Range ? head.hi : s.hi;
    const Cols rest(cols.begin() + 1, cols.end());
    const std::vector<std::pair<Int, Int>> cuts = pieces(lo, hi, rows, nullptr);
    return std::any_of(cuts.begin(), cuts.end(), [&](const std::pair<Int, Int>& piece) {
        return useful_row(rest, special_piece(piece.first, piece.second, rows),
                          Row(q.begin() + 1, q.end()));
    });
}

bool useful_row(const Cols& cols, const std::vector<Row>& rows, const Row& q) {
    if (cols.empty()) {
        return rows.empty();
    }
    const Space& s = *cols.front();
    if (s.kind == Space::Kind::Ctors) {
        return useful_ctors(s, cols, rows, q);
    }
    if (s.kind == Space::Kind::Ints) {
        return useful_ints(s, cols, rows, q);
    }
    // Infinite: a literal is covered by `_` and by the same literal; `_` only by `_`.
    const Pat& head = q.front();
    std::vector<Row> special;
    for (const Row& r : rows) {
        const Pat& h = r.front();
        if (h.kind == Pat::Kind::Any ||
            (head.kind == Pat::Kind::Ctor && h.kind == Pat::Kind::Ctor && h.ctor == head.ctor)) {
            special.emplace_back(r.begin() + 1, r.end());
        }
    }
    return useful_row(Cols(cols.begin() + 1, cols.end()), special, Row(q.begin() + 1, q.end()));
}

std::string int_text(Int v) {
    if (v == 0) {
        return "0";
    }
    const bool negative = v < 0;
    std::string out;
    while (v != 0) {
        const Int digit = v % 10;
        out.insert(out.begin(), static_cast<char>('0' + (negative ? -digit : digit)));
        v /= 10;
    }
    return negative ? "-" + out : out;
}

std::string show_pat(const Space& s, const Pat& p) {
    if (p.kind == Pat::Kind::Any) {
        return "_";
    }
    if (p.kind == Pat::Kind::Range) {
        return p.lo == p.hi ? int_text(p.lo) : int_text(p.lo) + "..=" + int_text(p.hi);
    }
    if (s.kind != Space::Kind::Ctors) {
        return "_";
    }
    std::string out = p.ctor < s.names.size() ? s.names[p.ctor] : "_";
    const std::vector<const Space*>& fields = s.ctors[p.ctor];
    if (fields.empty()) {
        return out;
    }
    if (s.is_struct) {
        out += " { ";
        for (std::size_t i = 0; i < fields.size(); ++i) {
            out += (i == 0 ? "" : ", ") +
                   (i < s.field_names.size() ? s.field_names[i] : std::string("_")) + ": " +
                   show_pat(*fields[i], p.kids[i]);
        }
        return out + " }";
    }
    out += "(";
    for (std::size_t i = 0; i < fields.size(); ++i) {
        out += (i == 0 ? "" : ", ") + show_pat(*fields[i], p.kids[i]);
    }
    return out + ")";
}
// NOLINTEND(misc-no-recursion)

} // namespace

std::optional<Pat> missing(const Space& space, const std::vector<Pat>& rows) {
    std::vector<Row> matrix;
    matrix.reserve(rows.size());
    for (const Pat& p : rows) {
        matrix.push_back({p});
    }
    std::optional<Row> w = missing_rows({&space}, matrix);
    if (!w) {
        return std::nullopt;
    }
    return std::move(w->front());
}

bool useful(const Space& space, const std::vector<Pat>& before, const Pat& row) {
    std::vector<Row> matrix;
    matrix.reserve(before.size());
    for (const Pat& p : before) {
        matrix.push_back({p});
    }
    return useful_row({&space}, matrix, {row});
}

std::string show(const Space& space, const Pat& pat) {
    return show_pat(space, pat);
}

} // namespace keel::types::exhaust
