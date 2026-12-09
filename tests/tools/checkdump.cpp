// checkdump: lex, parse, resolve and type-check one file, for the type checker's goldens. Usage:
//   checkdump [--types] [--diag=human|json] <file>
// A program that checks without errors is lowered to HIR and validated (KEEL-023): a problem is
// printed and the exit code is 3. The HIR itself is `keel check --dump-hir` (KEEL-050). --types
// prints every expression the checker
// typed, in source order (outer before inner): `line:col source-text : type`, with ` [ghost]` or `
// [spec]` after a non-exec mode. Then the diagnostics. Exit 0 if no errors, 1 if errors, 2 on bad
// usage.
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

void print_types(const keel::types::Typing& typing, const keel::SourceMap& sources) {
    std::vector<std::pair<const keel::ast::Expr*, keel::types::TypeId>> all(typing.exprs.begin(),
                                                                            typing.exprs.end());
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) {
        const keel::Span x = a.first->span;
        const keel::Span y = b.first->span;
        return x.lo != y.lo ? x.lo < y.lo : x.hi > y.hi;
    });
    for (const auto& [e, t] : all) {
        const auto at = sources.line_col(e->span.file, e->span.lo);
        std::string text(sources.text(e->span.file).substr(e->span.lo, e->span.len()));
        std::replace(text.begin(), text.end(), '\n', ' ');
        if (text.size() > 40) {
            text = text.substr(0, 37) + "...";
        }
        std::cout << at.line << ':' << at.col << ' ' << text << " : " << typing.types.name(t);
        if (const auto m = typing.modes.find(e);
            m != typing.modes.end() && m->second != keel::types::Mode::Exec) {
            std::cout << " [" << keel::types::mode_name(m->second)
                      << ']'; // keel-contracts(7) MODES
        }
        std::cout << '\n';
    }
}

} // namespace

int main(int argc, char** argv) {
    bool types = false;
    std::string_view format = "human";
    std::string path;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg =
            argv[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (arg == "--types") {
            types = true;
        } else if (arg == "--diag=human" || arg == "--diag=json") {
            format = arg.substr(7);
        } else if (!arg.starts_with("-") && path.empty()) {
            path = arg;
        } else {
            std::cerr << "usage: checkdump [--types] [--diag=human|json] <file>\n";
            return 2;
        }
    }
    std::ifstream in(path, std::ios::binary);
    if (path.empty() || !in) {
        std::cerr << "checkdump: cannot read '" << path << "'\n";
        return 2;
    }
    keel::SourceMap sources;
    const std::string_view name = std::string_view(path).substr(path.rfind('/') + 1);
    const keel::FileId file =
        sources.add(std::string(name), std::string(std::istreambuf_iterator<char>(in), {}));
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const auto tokens = keel::lex::lex(file, sources.text(file), names, sink);
    const keel::ast::Module& module = keel::parse::parse(file, tokens, names, arena, sink);
    const keel::resolve::Resolution resolution = keel::resolve::resolve(module, names, sink);
    keel::types::Typing typing = keel::types::check(module, resolution, names, sink);
    if (types) {
        print_types(typing, sources);
    }
    std::vector<std::string> problems;
    if (sink.error_count() == 0) { // the HIR validator runs on every accepted program
        const keel::hir::Module lowered = keel::types::lower(module, resolution, names, typing);
        problems = keel::hir::validate(lowered);
    }
    const auto diagnostics = sink.sorted();
    if (format == "json") {
        std::cout << keel::JsonRenderer("checkdump").render(diagnostics, sources);
    } else {
        std::cout << keel::HumanRenderer({.color = false}).render(diagnostics, sources);
    }
    for (const auto& p : problems) {
        std::cout << "HIR validation failed: " << p << '\n';
    }
    if (!problems.empty()) {
        return 3;
    }
    return sink.error_count() == 0 ? 0 : 1;
}
