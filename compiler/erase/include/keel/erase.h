// keel/erase.h: the public interface of keel_erase, and the only header other libraries may
// include. Responsibility: Ghost-code eraser: remove spec/ghost nodes after proof.
// Design: docs/architecture/09-codegen.md section 1 · Implemented by: KEEL-052
#pragma once

#include "keel/hir.h"

#include <string>
#include <vector>

namespace keel::erase {

// The exec program of a proven module: a new module with every exec function, and nothing else.
// Dropped: spec fns and lemmas, every requires/ensures/decreases, loop invariants and decreases,
// ghost lets, asserts, and lemma calls. What remains has the same types and locals (LocalIds keep
// their meaning) and runs exactly as before: the type checker made sure no exec value depends on
// what is dropped (docs/architecture/05-type-checker.md section 3).
//
// With `paranoid` (keel-build(1) PARANOID, KEEL-059) an `assert` C computes exactly as the proof
// reads it stays, as exec code, for the backend to check: comparisons, `&&`, `||`, `!` on bool,
// exec locals, fields, consts, literals, `.len` and enum variants, and no arithmetic (which is
// mathematical in an assert), indexing, call or spec-only node.
//
// Test blocks are dropped, unless `tests` (keel test, KEEL-060) keeps them.
struct Options {
    bool paranoid = false;
    bool tests = false;
};
[[nodiscard]] hir::Module erase(const hir::Module& module, const Options& options = {});

// The exec-only rule, from the erased module alone: no function that is not exec, no contract,
// no assert, no ghost or spec node, no ghost local. One line per problem; none means clean.
// With `paranoid`, an assert may remain if its condition is runnable and exec.
[[nodiscard]] std::vector<std::string> residue(const hir::Module& module,
                                               const Options& options = {});

} // namespace keel::erase
