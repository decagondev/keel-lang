// frontdump: the C++ front end's whole output for a file, the reference `keelc parse` is diffed
// against (KEEL-112, docs/architecture/13-bootstrap.md section 8). Usage:
//   frontdump [--quiet] <file>...
// For each file, in this order and format (`keelc parse` prints the same):
//   file <path>
//   the tree, as `keel check --dump-ast` prints it (ast::dump)
//   diag <code> <lo> <hi> <message>                 (the lexer's, then the parser's, as reported)
//     label <lo> <hi> <text> / note <text> / help <text>
// --quiet lexes and parses every file and prints only the number of nodes the dump would show:
// the benchmark's C++ side.
// Exit 0, or 2 when a file cannot be read.
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/support.h"

#include <cstddef>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

std::string span_text(std::optional<keel::Span> s) {
    return s ? std::to_string(s->lo) + " " + std::to_string(s->hi) : "- -";
}

void dump_diags(std::span<const keel::Diagnostic> diags, std::ostream& out) {
    for (const keel::Diagnostic& d : diags) {
        out << "diag " << keel::code_name(d.code) << ' ' << span_text(d.primary) << ' ' << d.message
            << '\n';
        for (const keel::Label& l : d.labels) {
            out << "  label " << span_text(l.span) << ' ' << l.text << '\n';
        }
        for (const std::string& n : d.notes) {
            out << "  note " << n << '\n';
        }
        if (d.help) {
            out << "  help " << *d.help << '\n';
        }
    }
}

// The front end on one file: its tree and every diagnostic, or (quiet) its node count.
std::size_t run(const std::string& path, const std::string& text, std::ostream* out) {
    keel::SourceMap sources;
    const keel::FileId file = sources.add(path, text);
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const std::vector<keel::lex::Token> tokens =
        keel::lex::lex(file, sources.text(file), names, sink);
    const keel::ast::Module& module = keel::parse::parse(file, tokens, names, arena, sink);
    if (out == nullptr) {
        std::size_t nodes = 0;
        keel::ast::walk(module, names, [&](const keel::ast::NodeInfo&) { ++nodes; });
        return nodes;
    }
    *out << "file " << path << '\n' << keel::ast::dump(module, sources, names);
    dump_diags(sink.reported(), *out);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    const bool quiet = !args.empty() && args[0] == "--quiet";
    std::size_t total = 0;
    for (std::size_t a = quiet ? 1 : 0; a < args.size(); ++a) {
        std::ifstream in(args[a], std::ios::binary);
        if (!in) {
            std::cerr << "frontdump: cannot read " << args[a] << '\n';
            return 2;
        }
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        total += run(args[a], text, quiet ? nullptr : &std::cout);
    }
    if (quiet) {
        std::cout << total << " nodes\n";
    }
    return 0;
}
