// keel/doc.h: the public interface of keel_doc, and the only header other libraries may include.
// Responsibility: API pages from declarations, contracts and `///` comments.
// Design: docs/architecture/12-tooling.md §2 · Spec: manual/keel-doc.1.md · Implemented by:
// KEEL-101
#pragma once

#include "keel/ast.h"
#include "keel/support.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace keel::doc {

// One module to document.
struct Unit {
    std::string name; // shown as: `std.vec`, `net.ipv4`, the root's file stem
    std::string page; // its page's file name without `.html`
    FileId file;
    const ast::Module* module = nullptr; // parsed without errors
    bool in_std = false;                 // for the compiler-written mark
};

struct Options {
    bool private_items = false; // --private
    std::string title;          // the package's name, `std`, or the file's stem
};

struct Page {
    std::string file; // `index.html`, `std.vec.html`, `style.css`
    std::string text;
};

// The pages of keel-doc(1): index.html, one per unit, and style.css.
[[nodiscard]] std::vector<Page> render(std::span<const Unit> units, const Interner& names,
                                       const SourceMap& sources, const Options& options);

// A `///` comment's text, its `///` taken off each line, as HTML (keel-doc(1) An entry, 3).
[[nodiscard]] std::string markdown(std::string_view text);

// keel-lsp(1) hover (KEEL-102): an item's declaration as its entry shows it, laid out by keel fmt
// without its body; the item must have no syntax error (ast::has_errors).
[[nodiscard]] std::string declaration(const ast::Item& item, const Interner& names);
// Its `///` comment's text, each line's `///` taken off; empty when it has none.
[[nodiscard]] std::string comment(const ast::Item& item, const SourceMap& sources);

// tools/site/style.css, as it was when keel was configured.
[[nodiscard]] std::string_view stylesheet();

} // namespace keel::doc
