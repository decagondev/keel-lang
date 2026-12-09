// Checks for the parser laws (docs/architecture/03-parser-and-ast.md §6), shared by the property
// tests and the parse fuzz target. It walks the tree with ast::walk, the traversal --dump-ast uses.
//   PARSE-002 span nesting: every node's span lies inside its parent's, siblings are in source
//             order and do not overlap, and every span lies inside the file.
//   PARSE-004 no silent errors: a tree with an error node comes with at least one error diagnostic.
// PARSE-003 (totality) is that the parse returned at all, under sanitizers and a timeout.
#pragma once

#include "keel/ast.h"
#include "keel/diag.h"

#include <string>
#include <vector>

namespace parse_oracle {

inline std::string check(const keel::ast::Module& module, const keel::Interner& names,
                         std::size_t file_size, std::size_t error_count) {
    struct Open {
        keel::Span span;
        std::uint32_t last_child_hi;
    };
    std::vector<Open> stack;
    std::string problem;
    bool has_error_node = false;
    keel::ast::walk(module, names, [&](const keel::ast::NodeInfo& n) {
        if (!problem.empty()) {
            return;
        }
        const std::string what = std::string(n.kind) + " at " + std::to_string(n.span.lo) + "-" +
                                 std::to_string(n.span.hi);
        has_error_node = has_error_node || std::string_view(n.kind).starts_with("error-");
        if (n.span.lo > n.span.hi || n.span.hi > file_size) {
            problem = "PARSE-002: " + what + " is not a valid span of the file";
            return;
        }
        if (n.depth != (stack.empty() ? 0 : stack.size())) {
            stack.resize(n.depth);
        }
        if (!stack.empty()) {
            Open& parent = stack.back();
            if (n.span.lo < parent.span.lo || n.span.hi > parent.span.hi) {
                problem = "PARSE-002: " + what + " is outside its parent " +
                          std::to_string(parent.span.lo) + "-" + std::to_string(parent.span.hi);
                return;
            }
            if (n.span.lo < parent.last_child_hi) {
                problem = "PARSE-002: " + what + " overlaps or precedes its previous sibling";
                return;
            }
            parent.last_child_hi = n.span.hi;
        }
        stack.push_back(Open{n.span, n.span.lo});
    });
    if (problem.empty() && has_error_node && error_count == 0) {
        problem = "PARSE-004: the tree has an error node but no error was reported";
    }
    return problem;
}

} // namespace parse_oracle
