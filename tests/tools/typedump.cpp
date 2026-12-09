// typedump: the C++ type checker's result for a program, the reference `keelc check` is diffed
// against (KEEL-136, docs/architecture/13-bootstrap.md section 10). Usage:
//   typedump [--quiet] --std DIR <file>...
// Each file is the root of a program loaded as namedump loads it (the root, the prelude, each std
// module used, from DIR), then resolved and checked as `keel check` checks it: every module's
// items in one program, in load order (compiler/driver/src/pipeline.cpp). For each file, in this
// order and format (`keelc check` prints the same):
//   file <path>
//   def <id> <type>                       each typed definition, by number
//   expr <module> <lo> <hi> <type> <mode> each expression the checker typed, sorted
//   method <module> <lo> <hi> -> <id> <self>
//                                         each method call: its method, how it takes self
//   instance <module> <lo> <hi> <type>... each call of a generic method: its type arguments
//   diag <code> <module> <lo> <hi> <message>, then label, note and help lines: the checker's
// A type is printed in full: as TypeTable::name prints it, but an ADT or alias with `#` and its
// definition's number, a type parameter with `@` and its index, so no two types print alike.
// Earlier stages' diagnostics are not printed. --quiet checks every file and prints only the
// number of typed expressions: the benchmark's C++ side.
// Exit 0, or 2 for bad usage or a file that cannot be read.
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/hir.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/support.h"
#include "keel/types.h"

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

// A type in full (see the header).
std::string type_text(const keel::hir::TypeTable& t, keel::hir::TypeId id) {
    using keel::hir::TypeKind;
    const keel::hir::Type& x = t[id];
    const auto list = [&](std::size_t from) {
        std::string s;
        for (std::size_t i = from; i < x.params.size(); ++i) {
            s += (i == from ? "" : ", ") + type_text(t, x.params[i]);
        }
        return s;
    };
    switch (x.kind) {
    case TypeKind::Array:
        return "[" + type_text(t, x.params[0]) + "; " +
               (x.params.size() > 1 ? type_text(t, x.params[1]) : "?") + "]";
    case TypeKind::Slice:
        return "[" + type_text(t, x.params[0]) + "]";
    case TypeKind::Ref:
        return (x.is_mut ? "&mut " : "& ") + type_text(t, x.params[0]);
    case TypeKind::Ptr:
        return (x.is_mut ? "*mut " : "*") + type_text(t, x.params[0]);
    case TypeKind::Range:
        return "Range<" + type_text(t, x.params[0]) + ">";
    case TypeKind::Fn:
        return "fn(" + list(0) + ") -> " + type_text(t, x.ret);
    case TypeKind::Adt:
        return x.label + "#" + std::to_string(x.def.raw()) +
               (x.params.empty() ? "" : "<" + list(0) + ">");
    case TypeKind::Refined:
        return x.label + "#" + std::to_string(x.def.raw()) + "(" + list(0) + ")";
    case TypeKind::Param:
        return x.label + "@" + std::to_string(x.len);
    case TypeKind::Seq:
    case TypeKind::Set:
    case TypeKind::Map:
        return t.name(id).substr(0, t.name(id).find('<')) + "<" + list(0) + ">";
    case TypeKind::Error:
    case TypeKind::Opaque:
    case TypeKind::Unit:
    case TypeKind::Never:
    case TypeKind::Bool:
    case TypeKind::Str:
    case TypeKind::Int:
    case TypeKind::MathInt:
    case TypeKind::Const:
        return t.name(id);
    }
    return "?";
}

std::string module_of(const Program& p, keel::Span s) {
    for (const Unit& u : p.units) {
        if (u.file == s.file) {
            return u.name.empty() ? "(root)" : u.name;
        }
    }
    return "-";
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
    keel::CollectingSink earlier; // the resolver's: namedump's business
    const keel::resolve::Resolution r = keel::resolve::resolve(units, p.names, earlier);
    // The program: every module's items in load order, as ParsePass builds it
    std::vector<const keel::ast::Item*> items;
    for (const Unit& u : p.units) {
        items.insert(items.end(), u.module->items.begin(), u.module->items.end());
    }
    keel::ast::Module program = *p.units.front().module;
    const std::span<const keel::ast::Item*> all =
        p.arena.make_array<const keel::ast::Item*>(items.size());
    std::copy(items.begin(), items.end(), all.begin());
    program.items = all;
    keel::CollectingSink diags;
    const keel::types::Typing typing = keel::types::check(program, r, p.names, diags);
    if (out == nullptr) {
        return typing.exprs.size();
    }
    std::ostream& o = *out;
    o << "file " << path << '\n';
    std::vector<std::pair<std::uint32_t, keel::hir::TypeId>> defs;
    for (const auto& [d, t] : typing.defs) {
        defs.emplace_back(d.raw(), t);
    }
    std::sort(defs.begin(), defs.end());
    for (const auto& [d, t] : defs) {
        o << "def " << d << ' ' << type_text(typing.types, t) << '\n';
    }
    const auto where = [&](keel::Span s) {
        return module_of(p, s) + " " + std::to_string(s.lo) + " " + std::to_string(s.hi);
    };
    std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t, std::string>> lines;
    for (const auto& [e, t] : typing.exprs) {
        const auto m = typing.modes.find(e);
        lines.emplace_back(
            module_of(p, e->span), e->span.lo, e->span.hi,
            "expr " + where(e->span) + " " + type_text(typing.types, t) + " " +
                std::string(m == typing.modes.end() ? "-" : keel::hir::mode_name(m->second)));
    }
    for (const auto& [e, m] : typing.methods) {
        static constexpr const char* kSelf[] = {"none", "value", "ref", "refmut"};
        lines.emplace_back(module_of(p, e->span), e->span.lo, e->span.hi,
                           "method " + where(e->span) + " -> " + std::to_string(m.method.raw()) +
                               " " + kSelf[static_cast<int>(m.self)]);
    }
    for (const auto& [e, args] : typing.instances) {
        std::string line = "instance " + where(e->span);
        for (const keel::hir::TypeId a : args) {
            line += " " + type_text(typing.types, a);
        }
        lines.emplace_back(module_of(p, e->span), e->span.lo, e->span.hi, line);
    }
    std::sort(lines.begin(), lines.end());
    for (const auto& l : lines) {
        o << std::get<3>(l) << '\n';
    }
    for (const keel::Diagnostic& d : diags.reported()) {
        o << "diag " << keel::code_name(d.code) << ' ' << (d.primary ? where(*d.primary) : "- - -")
          << ' ' << d.message << '\n';
        for (const keel::Label& l : d.labels) {
            o << "  label " << where(l.span) << ' ' << l.text << '\n';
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
        std::cerr << "usage: typedump [--quiet] --std DIR <file>...\n";
        return 2;
    }
    std::size_t total = 0;
    for (const std::string& f : files) {
        const auto text = read(f);
        if (!text) {
            std::cerr << "typedump: cannot read " << f << '\n';
            return 2;
        }
        total += run(f, *text, *std_dir, quiet ? nullptr : &std::cout);
    }
    if (quiet) {
        std::cout << total << " expressions\n";
    }
    return 0;
}
