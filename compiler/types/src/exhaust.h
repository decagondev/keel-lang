// Exhaustiveness and reachability of `match` (KEEL-026; keel-control(7) MATCH), on an abstract
// description of values and patterns, so law EXH-001 can compare it with brute force. Internal to
// keel_types. The algorithm is usefulness over a pattern matrix (Maranget, "Warnings for pattern
// matching", 2007), with integer ranges split at the boundaries the patterns use.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace keel::types::exhaust {

__extension__ typedef __int128 Int; // NOLINT(modernize-use-using): as keel/logic.h

// The values of a type.
struct Space {
    enum class Kind { Ctors, Ints, Infinite };
    Kind kind = Kind::Infinite;
    // Ctors: one entry per constructor (an enum's variants; false and true; a struct's or ()'s one
    // constructor), each the spaces of its fields. A space with no constructors has no values.
    std::vector<std::vector<const Space*>> ctors;
    std::vector<std::string> names;       // Ctors: for messages ("Some", "true")
    std::vector<std::string> field_names; // a struct's (one constructor): "Point { x: _ }"
    bool is_struct = false;
    Int lo = 0; // Ints: the values lo..=hi
    Int hi = 0;
    // Infinite: values only `_` covers (str, arrays, slices); literals are constructors of it that
    // never complete it.
};

// A pattern over a Space.
struct Pat {
    enum class Kind { Any, Ctor, Range };
    Kind kind = Kind::Any;
    std::size_t ctor = 0;  // Ctor: which constructor (for Infinite: which literal)
    std::vector<Pat> kids; // Ctor: one per field
    Int lo = 0;            // Range: lo..=hi
    Int hi = 0;
};

// A value of `space` that no row matches, as a pattern (Any where any value would do); nothing
// if the rows cover every value.
[[nodiscard]] std::optional<Pat> missing(const Space& space, const std::vector<Pat>& rows);

// Does `row` match some value no row of `before` matches? (W0004 when not.)
[[nodiscard]] bool useful(const Space& space, const std::vector<Pat>& before, const Pat& row);

// `pat` as it would be written: `Rect(_, _)`, `Some(5..=255)`, `Point { x: true, y: _ }`.
[[nodiscard]] std::string show(const Space& space, const Pat& pat);

} // namespace keel::types::exhaust
