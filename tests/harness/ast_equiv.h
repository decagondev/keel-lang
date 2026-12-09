// `≅` for law PARSE-001: two trees are equivalent when their structure (node kinds and labels, in
// order and nesting) is the same, ignoring spans, source parentheses (Paren nodes: the printer may
// add them where grouping needs them) and `;` after a statement that is not a block's value.
#pragma once

#include "keel/ast.h"
#include "keel/fmt.h"

#include <string>
#include <vector>

namespace ast_equiv {

inline std::string structure(const keel::ast::Module& module, const keel::Interner& names) {
    return keel::fmt::structure(module, names); // keel fmt checks its output with the same
}

// structure() split per item (the lines at depth 1 and below), for comparing items one by one.
inline std::vector<std::string> item_structures(const keel::ast::Module& module,
                                                const keel::Interner& names) {
    std::vector<std::string> items;
    std::string all = structure(module, names);
    std::size_t at = all.find('\n') + 1; // skip the module line
    while (at < all.size()) {
        std::size_t next = at;
        do {
            next = all.find('\n', next) + 1;
        } while (next < all.size() && all.compare(next, 4, "    ") == 0);
        items.push_back(all.substr(at, next - at));
        at = next;
    }
    return items;
}

} // namespace ast_equiv
