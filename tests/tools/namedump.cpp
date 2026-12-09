// namedump: the C++ resolver's whole result for a program, the reference `keelc resolve` is diffed
// against (KEEL-113, docs/architecture/13-bootstrap.md section 9). Usage:
//   namedump [--quiet] --std DIR <file>...
// Each file is the root of a program built as `keel check` builds it (compiler/driver/src/
// pipeline.cpp): the root, then the prelude (std.core, std.option, std.result), then each std
// module a module uses, transitively, read from DIR (DIR/x.kl is std.x) instead of the sources
// compiled into keel. For each file, in this order and format (`keelc resolve` prints the same):
//   file <path>
//   module <name> <path>                each module in name order; the root's name is `(root)`
//   def <id> <module> <lo> <hi> <kind> <name> [pub] [ghost] [mut] [in <id>]
//                                       every definition, by number; `- - -` when it has no place
//   use <module> <lo> <hi> -> <id> | deferred | twice
//                                       every name use, in source order
//   diag <code> <module> <lo> <hi> <message>, then `  label <module> <lo> <hi> <text>`, `  note`
//                                       and `  help` lines: the resolver's, as reported
// Lexer and parser diagnostics are frontdump's business and not printed. --quiet resolves every
// file and prints only the number of name uses: the benchmark's C++ side.
// Exit 0, or 2 for bad usage or a file that cannot be read.
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/support.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

namespace fs = std::filesystem;

std::optional<std::string> read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>(in), {}};
}

struct Unit {
    std::string name; // "" for the root
    std::string path;
    keel::FileId file;
    const keel::ast::Module* module = nullptr;
};

struct Program {
    keel::SourceMap sources;
    keel::Interner names;
    keel::Arena arena;
    keel::CollectingSink parse_diags; // not printed
    std::vector<Unit> units;
    const fs::path* std_dir = nullptr;

    bool loaded(const std::string& name) const {
        return std::any_of(units.begin(), units.end(),
                           [&](const Unit& u) { return u.name == name; });
    }
    // std.x from DIR/x.kl (std.a.b from DIR/a/b.kl), if that file exists: as std_sources() has it
    void add_std(const std::string& name) {
        std::string rel = name.substr(4);
        std::replace(rel.begin(), rel.end(), '.', '/');
        rel += ".kl";
        const auto text = read(*std_dir / rel);
        if (!text || loaded(name)) {
            return;
        }
        const keel::FileId file = sources.add("std/" + rel, *text);
        units.push_back({name, "std/" + rel, file, nullptr});
    }
};

// pipeline.cpp's std_imports: each `use std.x` with a source joins the program, once.
void std_imports(Program& p, const keel::ast::Module& m) {
    for (const keel::ast::Item* it : m.items) {
        if (it->kind != keel::ast::ItemKind::Use) {
            continue;
        }
        const auto& u = keel::ast::as<keel::ast::UseItem>(*it);
        if (u.path.size() < 2 || p.names.str(u.path[0].name) != "std") {
            continue;
        }
        std::string name;
        for (const keel::ast::Ident& seg : u.path) {
            name += (name.empty() ? "" : ".") + std::string(p.names.str(seg.name));
        }
        p.add_std(name);
    }
}

std::string span_of(const Program& p, keel::Span s) {
    for (const Unit& u : p.units) {
        if (u.file == s.file) {
            return (u.name.empty() ? "(root)" : u.name) + " " + std::to_string(s.lo) + " " +
                   std::to_string(s.hi);
        }
    }
    return "- - -";
}

std::size_t run(const std::string& path, const std::string& text, const fs::path& std_dir,
                std::ostream* out) {
    Program p;
    p.std_dir = &std_dir;
    const keel::FileId root = p.sources.add(path, text);
    p.units.push_back({"", path, root, nullptr});
    for (const std::string name : {"std.core", "std.option", "std.result"}) { // prelude()
        p.add_std(name);
    }
    for (std::size_t i = 0; i < p.units.size(); ++i) { // grows as std modules are found
        const auto tokens = keel::lex::lex(p.units[i].file, p.sources.text(p.units[i].file),
                                           p.names, p.parse_diags);
        p.units[i].module =
            &keel::parse::parse(p.units[i].file, tokens, p.names, p.arena, p.parse_diags);
        std_imports(p, *p.units[i].module);
    }
    std::vector<keel::resolve::Unit> units;
    for (const Unit& u : p.units) {
        units.push_back({u.name, u.module});
    }
    keel::CollectingSink diags;
    const keel::resolve::Resolution r = keel::resolve::resolve(units, p.names, diags);
    if (out == nullptr) {
        return r.uses.size();
    }
    std::ostream& o = *out;
    o << "file " << path << '\n';
    std::vector<const Unit*> sorted;
    for (const Unit& u : p.units) {
        sorted.push_back(&u);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Unit* a, const Unit* b) { return a->name < b->name; });
    for (const Unit* u : sorted) {
        o << "module " << (u->name.empty() ? "(root)" : u->name) << ' ' << u->path << '\n';
    }
    const auto defs = r.defs.all();
    for (std::size_t i = 0; i < defs.size(); ++i) {
        const keel::resolve::Def& d = defs[i];
        o << "def " << i << ' ' << (d.span.hi > d.span.lo ? span_of(p, d.span) : "- - -") << ' '
          << keel::resolve::kind_name(d.kind) << ' '
          << (d.name.valid() ? std::string(p.names.str(d.name)) : "_");
        if (d.is_pub) {
            o << " pub";
        }
        if (d.is_ghost) {
            o << " ghost";
        }
        if (d.is_mut) {
            o << " mut";
        }
        if (d.parent.valid()) {
            o << " in " << d.parent.raw();
        }
        o << '\n';
    }
    std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t, std::string>> uses;
    for (const auto& [node, use] : r.uses) {
        std::string module = "-";
        for (const Unit& u : p.units) {
            if (u.file == use.span.file) {
                module = u.name.empty() ? "(root)" : u.name;
            }
        }
        const std::string to = use.deferred      ? "deferred"
                               : use.def.valid() ? std::to_string(use.def.raw())
                                                 : "twice";
        uses.emplace_back(module, use.span.lo, use.span.hi, to);
    }
    std::sort(uses.begin(), uses.end());
    for (const auto& [module, lo, hi, to] : uses) {
        o << "use " << module << ' ' << lo << ' ' << hi << " -> " << to << '\n';
    }
    for (const keel::Diagnostic& d : diags.reported()) {
        o << "diag " << keel::code_name(d.code) << ' '
          << (d.primary ? span_of(p, *d.primary) : "- - -") << ' ' << d.message << '\n';
        for (const keel::Label& l : d.labels) {
            o << "  label " << span_of(p, l.span) << ' ' << l.text << '\n';
        }
        for (const std::string& n : d.notes) {
            o << "  note " << n << '\n';
        }
        if (d.help) {
            o << "  help " << *d.help << '\n';
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    bool quiet = false;
    std::optional<fs::path> std_dir;
    std::vector<std::string> files;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--quiet") {
            quiet = true;
        } else if (args[i] == "--std" && i + 1 < args.size()) {
            std_dir = args[++i];
        } else {
            files.push_back(args[i]);
        }
    }
    if (!std_dir) {
        std::cerr << "usage: namedump [--quiet] --std DIR <file>...\n";
        return 2;
    }
    std::size_t total = 0;
    for (const std::string& f : files) {
        const auto text = read(f);
        if (!text) {
            std::cerr << "namedump: cannot read " << f << '\n';
            return 2;
        }
        total += run(f, *text, *std_dir, quiet ? nullptr : &std::cout);
    }
    if (quiet) {
        std::cout << total << " uses\n";
    }
    return 0;
}
