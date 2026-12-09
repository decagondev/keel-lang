// keel/fmt.h: the public interface of keel_fmt, and the only header other libraries may include.
// Responsibility: Canonical formatter over the AST.
// Design: docs/architecture/12-tooling.md · Layout: manual/keel-fmt.1.md LAYOUT
// Implemented by: KEEL-014 (the printer), KEEL-100 (comments, line breaking, --check)
#pragma once

#include "keel/ast.h"
#include "keel/support.h"

#include <string>
#include <string_view>
#include <vector>

namespace keel::fmt {

// Prints `module` in the canonical layout. `source` is the text the module was parsed from, used
// only for `///` doc comments; pass "" for a module built in memory. The module must be free of
// Error nodes. Law PARSE-001: parse(print(m)) is m up to spans, kept parentheses and
// meaningless `;`, and printing that again gives the same text.
[[nodiscard]] std::string print(const ast::Module& module, const Interner& names,
                                std::string_view source);

// keel fmt (KEEL-100): print, keeping `source`'s `//` comments (rule 16) and blank lines (rule
// 17), with lines broken at 100 columns (rule 18). `misplaced` holds each comment it had no place
// for (F0001); when it is not empty, `text` lacks them and must not be written.
struct Formatted {
    std::string text;
    std::vector<Span> misplaced;
};
[[nodiscard]] Formatted format(const ast::Module& module, const Interner& names,
                               std::string_view source, FileId file);

// The tree as keel fmt must keep it: node kinds and labels, in order and nesting, without spans,
// source parentheses or a `;` that changes nothing (law PARSE-001's ≅).
[[nodiscard]] std::string structure(const ast::Module& module, const Interner& names);

// Rule 18 alone: each line of `text` longer than 100 columns broken (KEEL-100).
[[nodiscard]] std::string wrap(const std::string& text);

} // namespace keel::fmt
