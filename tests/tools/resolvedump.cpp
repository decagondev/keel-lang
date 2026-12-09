// resolvedump: lex, parse and resolve one file, and print what `keel check --dump-names` will
// print (KEEL-050), so resolver golden tests exist before the driver does. Usage:
//   resolvedump [--uses] [--diag=human|json] <file>
// --uses prints every name use in source order: `line:col name -> kind (line:col)`, where the
// position is the definition's (absent for built-in and prelude names) and `deferred` marks a
// bare variant left to the type checker. Then the diagnostics. Exit 0 if no errors, 1 if
// errors, 2 on bad usage.
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

void print_uses(const keel::resolve::Resolution& r, const keel::SourceMap& sources) {
    std::vector<const keel::resolve::Use*> uses;
    uses.reserve(r.uses.size());
    for (const auto& [node, use] : r.uses) {
        uses.push_back(&use);
    }
    std::sort(uses.begin(), uses.end(), [](const auto* a, const auto* b) {
        return a->span.lo != b->span.lo ? a->span.lo < b->span.lo : a->span.hi < b->span.hi;
    });
    for (const auto* u : uses) {
        const auto at = sources.line_col(u->span.file, u->span.lo);
        std::cout << at.line << ':' << at.col << ' '
                  << sources.text(u->span.file).substr(u->span.lo, u->span.len()) << " -> ";
        if (u->deferred) {
            std::cout << "deferred variant\n";
            continue;
        }
        const keel::resolve::Def& d = r.defs[u->def];
        std::cout << keel::resolve::kind_name(d.kind);
        if (d.span.hi > d.span.lo) {
            const auto def_at = sources.line_col(d.span.file, d.span.lo);
            std::cout << " (" << def_at.line << ':' << def_at.col << ')';
        }
        std::cout << '\n';
    }
}

} // namespace

int main(int argc, char** argv) {
    bool uses = false;
    std::string_view format = "human";
    std::string path;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg =
            argv[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (arg == "--uses") {
            uses = true;
        } else if (arg == "--diag=human" || arg == "--diag=json") {
            format = arg.substr(7);
        } else if (!arg.starts_with("-") && path.empty()) {
            path = arg;
        } else {
            std::cerr << "usage: resolvedump [--uses] [--diag=human|json] <file>\n";
            return 2;
        }
    }
    std::ifstream in(path, std::ios::binary);
    if (path.empty() || !in) {
        std::cerr << "resolvedump: cannot read '" << path << "'\n";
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
    if (uses) {
        print_uses(resolution, sources);
    }
    const auto diagnostics = sink.sorted();
    if (format == "json") {
        std::cout << keel::JsonRenderer("resolvedump").render(diagnostics, sources);
    } else {
        std::cout << keel::HumanRenderer({.color = false}).render(diagnostics, sources);
    }
    return sink.error_count() == 0 ? 0 : 1;
}
