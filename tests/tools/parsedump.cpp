// parsedump: what tests drive the parser and the printer through (%{parsedump}). Usage:
//   parsedump (--parens | --print) [--diag=human|json] <file>
// --parens prints, for each top-level function, each contract and an `= expr` body as
//   `<source>  =>  <fully parenthesized>` (ast::parenthesize: PARSE-008's groupings);
// --print prints the file as fmt::print lays it out, if it has no syntax errors (PARSE-001).
// Both may be given: groupings first. The diagnostics follow, human or JSON. Exit 1 when there is
// a syntax error, 2 for bad usage or a file that cannot be read.
//
// (Rebuilt in KEEL-112 from the tool's tests and behaviour, after its source was overwritten; the
// rebuilt tool was checked against the old binary on every test input, both modes and formats.)
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/fmt.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/support.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

int usage() {
    std::cerr << "usage: parsedump (--parens | --print) [--diag=human|json] <file>\n";
    return 2;
}

// `<source>  =>  <groups>` for one expression.
void grouping(const keel::ast::Expr& e, std::string_view text, const keel::Interner& names) {
    std::cout << text.substr(e.span.lo, e.span.hi - e.span.lo) << "  =>  "
              << keel::ast::parenthesize(e, names) << '\n';
}

void print_groupings(const keel::ast::Module& module, std::string_view text,
                     const keel::Interner& names) {
    for (const keel::ast::Item* item : module.items) {
        if (item->kind != keel::ast::ItemKind::Fn) {
            continue;
        }
        const auto& fn = keel::ast::as<keel::ast::FnItem>(*item);
        for (const keel::ast::Contract& c : fn.contracts) {
            grouping(*c.expr, text, names);
        }
        if (fn.expr_body && fn.body != nullptr) {
            grouping(*fn.body, text, names);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    bool parens = false;
    bool print = false;
    bool json = false;
    std::string path;
    bool have_path = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--parens") {
            parens = true;
        } else if (arg == "--print") {
            print = true;
        } else if (arg == "--diag=human") {
            json = false;
        } else if (arg == "--diag=json") {
            json = true;
        } else if (arg.starts_with("-") || have_path) {
            return usage();
        } else {
            path = arg;
            have_path = true;
        }
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::cerr << "parsedump: cannot read '" << path << "'\n";
        return 2;
    }
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    keel::SourceMap sources;
    const keel::FileId file = sources.add(std::filesystem::path(path).filename().string(), text);
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const std::vector<keel::lex::Token> tokens =
        keel::lex::lex(file, sources.text(file), names, sink);
    const keel::ast::Module& module = keel::parse::parse(file, tokens, names, arena, sink);
    const bool errors = sink.error_count() > 0;
    if (parens) {
        print_groupings(module, sources.text(file), names);
    }
    if (print && !errors) {
        std::cout << keel::fmt::print(module, names, sources.text(file));
    }
    const std::vector<keel::Diagnostic> diags = sink.sorted();
    if (json) {
        std::cout << keel::JsonRenderer("parsedump").render(diags, sources);
    } else {
        std::cout << keel::HumanRenderer().render(diags, sources);
    }
    return errors ? 1 : 0;
}
