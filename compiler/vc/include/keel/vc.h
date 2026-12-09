// keel/vc.h: the public interface of keel_vc, and the only header other libraries may include.
// Responsibility: Verification-condition generation: passification, WP, obligations.
// Design: docs/architecture/07-verification.md · Implemented by: KEEL-032, KEEL-033, KEEL-036
#pragma once

#include "keel/hir.h"
#include "keel/logic.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace keel::vc {

// What an obligation proves; each is one keel-errors(7) V code.
enum class Kind : std::uint8_t {
    Precondition,   // V0001: a callee's requires, at a call
    Postcondition,  // V0002: an ensures clause, at a return
    Overflow,       // V0003: a machine operation's result fits its type (KEEL-033)
    Bounds,         // V0004: an index, or a slicing's ends, within the sequence (KEEL-037)
    InvariantEntry, // V0005: a loop invariant holds before the first iteration (KEEL-036)
    InvariantKept,  // V0006: a loop invariant holds again after an iteration (KEEL-036)
    Termination,    // V0007: a loop's or a recursive call's measure is >= 0 and shrinks (KEEL-036)
    Assertion,      // V0008: an assert
    DivisionByZero, // V0009: a divisor is not zero, and not MIN / -1 (KEEL-033)
    Cast,           // V0010: a narrowing `as` keeps the value (KEEL-033)
    Unsupported,    // V0011: a construct the prover cannot handle yet; `reason` names it
    Law,            // V0013: a law's rule, for every value of its parameters (KEEL-041)
    TypeInvariant,  // V0012: a struct's invariant or a refinement's `where`, where a value flows
                    // in (KEEL-040)
    Unreachable,    // V0014: an unreachable() call is on no feasible path (KEEL-044)
    Shift,          // V0015: a shift amount is below the bit width (KEEL-033)
    Boundary,       // V0016: a str slicing's ends are character boundaries (KEEL-093)
    TraitLaw,       // T0020: a trait's law, for one impl's type (KEEL-028)
};

// A source variable as it was when an obligation was made, for counterexamples (KEEL-034).
struct SourceVar {
    std::string name;  // as written: `a`, `total`
    std::string logic; // its version in the query: `a`, `total@2`
    hir::TypeId type;
    // An array or slice (KEEL-037): query constants equal to its length and its first elements,
    // so a model shows `a = [3, 5]`. Empty for anything else.
    std::string len;
    std::vector<std::string> elems;
    // A struct or enum (KEEL-040), so a model shows `P { x: 1, y: 2 }` or `Some(3)`: the type's
    // name, its fields' query constants, or the variant number's and each variant's payloads'.
    // A part that is itself a struct, enum or array has an empty logic name, shown as `..`.
    struct Part {
        std::string label; // the field's name; empty for a payload
        std::string logic;
        hir::TypeId type;
    };
    std::string shape; // the struct's name; empty for anything else
    std::vector<Part> fields;
    std::string tag; // an enum's variant number
    std::vector<std::string> variants;
    std::vector<std::vector<Part>> payloads;
};

struct Obligation {
    Kind kind = Kind::Unsupported;
    Span span;                   // what was not proven: the ensures clause, the operation, the call
    std::optional<Span> related; // a second place: the return a postcondition fails on, the loop
    std::string related_label;   // what to call it ("on this return", "this loop"); empty: by kind
    std::string function;        // the function it belongs to
    std::string detail;          // e.g. "u32 addition may exceed u32.MAX", "`g`'s requires"
    logic::Query query;          // valid exactly when the obligation holds (not for Unsupported)
    // query.assumptions[path_from, path_to): what the path assumes there (requires, conditions,
    // invariants, earlier goals); before them the facts every value has, after them the
    // counterexample probes. For `keel prove --explain` (KEEL-039).
    std::size_t path_from = 0;
    std::size_t path_to = 0;
    std::vector<SourceVar> vars; // the source variables in scope there, at their versions
};

// Every obligation of a module, and the logic table their terms live in.
struct Obligations {
    logic::Logic logic;
    std::vector<Obligation> items;
};

// The obligations of every exec function and lemma in `module` (docs/architecture
// 07-verification.md): modular, by forward symbolic execution over passified values.
// `include`, when set, picks the functions whose obligations are made (keel lsp skips std's own:
// KEEL-093); the others are still called by their contracts.
[[nodiscard]] std::unique_ptr<Obligations>
generate(const hir::Module& module, const Interner& names,
         const std::function<bool(const hir::Function&)>& include = {});

} // namespace keel::vc
