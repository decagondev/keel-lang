// owndump: where the C++ ownership pass's KIR comes from in the source, the reference `keelc own`
// is diffed against (KEEL-137, docs/architecture/13-bootstrap.md section 12). Usage:
//   owndump [--quiet] --std DIR <file>...
// Each file is the root of a program loaded, resolved and checked as typedump does, then lowered
// to HIR and to KIR as `keel check` lowers it (compiler/driver/src/pipeline.cpp). For each file:
//   file <path>
// then, for a program that checked and lowered without errors, for each exec function's body in
// order (`keel check --dump-kir` prints the KIR itself):
//   body <n>
//   bb <i>
//   stmt <kind> <span> [<operand span>...]   each statement: an assignment's operands, a call's
//                                            callee then arguments
//   term <kind> <span> [<cond span>]         its terminator: a branch's condition
// then what the move check (O0001, O0007; compiler/own/src/moves.cpp) and the borrow check (O0002
// to O0006; borrows.cpp) report, sorted as `keel check` shows them, as typedump prints diagnostics:
//   diag <code> <span> <message>, then label, note and help lines
// A span is `<module> <lo> <hi>`, the module `(root)` for the file given; `-` is none (an operand
// that lowering made, such as `()` or a junction's flag). Spans are what ownership diagnostics
// point at: this shows they are the same before the checks are compared. --quiet prints only
// the number of KIR statements: the benchmark's C++ side.
// Exit 0, or 2 for bad usage or a file that cannot be read.
#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/hir.h"
#include "keel/lex.h"
#include "keel/own.h"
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

std::string module_of(const Program& p, keel::Span s) {
    for (const Unit& u : p.units) {
        if (u.file == s.file) {
            return u.name.empty() ? "(root)" : u.name;
        }
    }
    return "-";
}

std::string where(const Program& p, keel::Span s) {
    if (!s.file.valid()) {
        return "-";
    }
    return module_of(p, s) + " " + std::to_string(s.lo) + " " + std::to_string(s.hi);
}

std::string operand(const Program& p, const keel::own::Operand& o) {
    return " " + where(p, o.span);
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
    keel::types::Typing typing = keel::types::check(program, r, p.names, diags);
    if (out != nullptr) {
        *out << "file " << path << '\n';
    }
    if (diags.error_count() != 0 || p.parse_diags.error_count() != 0 ||
        earlier.error_count() != 0) {
        return 0; // keel lowers only a program with no errors
    }
    const keel::hir::Module hir = keel::types::lower(program, r, p.names, typing, &diags);
    if (diags.error_count() != 0) {
        return 0;
    }
    const keel::own::Program kir = keel::own::lower(hir);
    std::size_t n = 0;
    for (const keel::own::Body& b : kir.bodies) {
        for (const keel::own::Block& bb : b.blocks) {
            n += bb.stmts.size();
        }
    }
    // the move check's and the borrow check's, sorted as `keel check` shows them
    keel::CollectingSink found;
    keel::own::check_moves(kir, hir, p.names, found);
    keel::own::check_borrows(kir, hir, p.names, found);
    if (out == nullptr) {
        return n;
    }
    std::ostream& o = *out;
    static constexpr const char* kStmt[] = {"assign", "call", "live", "dead", "drop"};
    static constexpr const char* kTerm[] = {"none", "goto", "branch", "return", "unreachable"};
    for (std::size_t i = 0; i < kir.bodies.size(); ++i) {
        const keel::own::Body& b = kir.bodies[i];
        o << "body " << i << '\n';
        for (std::size_t j = 0; j < b.blocks.size(); ++j) {
            o << "bb " << j << '\n';
            for (const keel::own::Stmt& s : b.blocks[j].stmts) {
                o << "stmt " << kStmt[static_cast<int>(s.kind)] << ' ' << where(p, s.span);
                if (s.kind == keel::own::StmtKind::Assign) {
                    for (const keel::own::Operand& x : s.rvalue.ops) {
                        o << operand(p, x);
                    }
                } else if (s.kind == keel::own::StmtKind::Call) {
                    o << operand(p, s.callee);
                    for (const keel::own::Operand& x : s.args) {
                        o << operand(p, x);
                    }
                }
                o << '\n';
            }
            const keel::own::Terminator& t = b.blocks[j].term;
            o << "term " << kTerm[static_cast<int>(t.kind)] << ' ' << where(p, t.span);
            if (t.kind == keel::own::TermKind::Branch) {
                o << operand(p, t.cond);
            }
            o << '\n';
        }
    }
    for (const keel::Diagnostic& d : found.sorted()) {
        o << "diag " << keel::code_name(d.code) << ' ' << (d.primary ? where(p, *d.primary) : "-")
          << ' ' << d.message << '\n';
        for (const keel::Label& l : d.labels) {
            o << "  label " << where(p, l.span) << ' ' << l.text << '\n';
        }
        for (const std::string& note : d.notes) {
            o << "  note " << note << '\n';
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
        std::cerr << "usage: owndump [--quiet] --std DIR <file>...\n";
        return 2;
    }
    std::size_t total = 0;
    for (const std::string& f : files) {
        const auto text = read(f);
        if (!text) {
            std::cerr << "owndump: cannot read " << f << '\n';
            return 2;
        }
        total += run(f, *text, *std_dir, quiet ? nullptr : &std::cout);
    }
    if (quiet) {
        std::cout << total << " KIR statements\n";
    }
    return 0;
}
