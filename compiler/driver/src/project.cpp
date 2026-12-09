// keel lsp's projects (keel-lsp(1) What it compiles, KEEL-102), and a package's modules on disk,
// which keel check reads too.
#include "project.h"

#include "keel/driver.h"
#include "manifest.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <system_error>

namespace keel::driver {

bool is_module_name(std::string_view s) {
    const auto letter = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    return !s.empty() && letter(s[0]) && std::all_of(s.begin(), s.end(), [&](char c) {
        return letter(c) || (c >= '0' && c <= '9');
    });
}

std::optional<std::vector<ModuleFile>>
module_files(const std::filesystem::path& root, std::filesystem::path& bad, std::string& segment) {
    const std::filesystem::path src = root.parent_path();
    std::error_code ec;
    std::vector<std::filesystem::path> found;
    for (auto it = std::filesystem::recursive_directory_iterator(src, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_regular_file(ec) && it->path().extension() == ".kl" && it->path() != root) {
            found.push_back(it->path());
        }
    }
    std::sort(found.begin(), found.end());
    std::vector<ModuleFile> out;
    for (const std::filesystem::path& p : found) {
        std::string name;
        std::filesystem::path rel = p.lexically_relative(src); // named: replace_extension()
        rel.replace_extension();                               // returns a reference into it
        for (const auto& seg : rel) {
            const std::string part = seg.string();
            if (!is_module_name(part)) {
                bad = p;
                segment = part;
                return std::nullopt;
            }
            name += (name.empty() ? "" : ".") + part;
        }
        out.push_back({p, std::move(name)});
    }
    return out;
}

namespace {

std::optional<std::string> read_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// `file` is inside `dir`, by their names (both absolute and normal).
bool inside(const std::filesystem::path& file, const std::filesystem::path& dir) {
    const auto [d, f] = std::mismatch(dir.begin(), dir.end(), file.begin(), file.end());
    return d == dir.end() && f != file.end();
}

// The first diagnostic of a keel.toml that has one, its place written into its message.
Diagnostic placed(const CollectingSink& sink, const SourceMap& sources) {
    Diagnostic d = sink.sorted().front();
    if (d.primary) {
        const LineCol at = sources.line_col(d.primary->file, d.primary->lo);
        d.message = std::string(sources.path(d.primary->file)) + ":" + std::to_string(at.line) +
                    ":" + std::to_string(at.col) + ": " + d.message;
        d.primary.reset();
    }
    d.labels.clear(); // their spans are in a SourceMap that ends here
    return d;
}

} // namespace

namespace {

// The package whose keel.toml is in `at`, or the diagnostic that says why it is unusable.
std::variant<Project, Diagnostic> package_at(const std::filesystem::path& at) {
    const std::filesystem::path toml = at / "keel.toml";
    const std::optional<std::string> text = read_file(toml);
    if (!text) {
        return Diagnostic(Code::D0001, std::nullopt, "cannot read `" + toml.string() + "`");
    }
    SourceMap sources;
    const FileId id = sources.add(toml.string(), *text);
    CollectingSink sink;
    const std::optional<Manifest> m = read_manifest(*text, id, sink, version());
    if (!m) {
        return placed(sink, sources);
    }
    std::error_code ec;
    Project p{.root = at, .source = at / "src" / "main.kl", .package = true, .proof = {}};
    if (!std::filesystem::exists(p.source, ec)) {
        p.source = at / "src" / "lib.kl";
    }
    if (!std::filesystem::exists(p.source, ec)) {
        return Diagnostic(Code::D0001, std::nullopt,
                          "package `" + m->name + "` has no `src/main.kl` or `src/lib.kl`");
    }
    if (m->timeout_ms) {
        p.proof.limits.timeout = std::chrono::milliseconds(*m->timeout_ms);
    }
    if (m->jobs) {
        p.proof.jobs = *m->jobs;
    }
    p.solver = m->solver;
    return p;
}

} // namespace

std::variant<Project, Diagnostic> find_project(const std::filesystem::path& file) {
    const std::filesystem::path f = file.lexically_normal();
    std::error_code ec;
    for (std::filesystem::path at = f.parent_path(); !at.empty(); at = at.parent_path()) {
        if (std::filesystem::exists(at / "keel.toml", ec)) {
            if (!inside(f, at / "src")) {
                break; // keel.toml(5): a package's modules are under its src/
            }
            return package_at(at);
        }
        if (at == at.parent_path()) {
            break;
        }
    }
    return Project{.root = f, .source = f, .package = false, .proof = {}};
}

bool load_project(const Project& project, const OpenText& open, CompilerContext& ctx,
                  std::string& why) {
    const auto add = [&](const std::filesystem::path& p, std::string name) {
        const std::string* held = open ? open(p) : nullptr;
        std::optional<std::string> text = held != nullptr ? std::optional(*held) : read_file(p);
        if (!text) {
            why = "cannot read `" + p.string() + "`";
            return false;
        }
        const FileId file = ctx.sources.add(p.string(), std::move(*text));
        if (ctx.units.empty()) {
            ctx.file = file;
        }
        ctx.units.push_back({std::move(name), file, {}, nullptr});
        return true;
    };
    if (!add(project.source, "")) {
        return false;
    }
    if (!project.package) {
        return true;
    }
    std::filesystem::path bad;
    std::string segment;
    const std::optional<std::vector<ModuleFile>> found = module_files(project.source, bad, segment);
    if (!found) {
        why = "`" + bad.string() + "` is not a module: `" + segment +
              "` is not a name (keel-modules(7))";
        return false;
    }
    return std::all_of(found->begin(), found->end(),
                       [&](const ModuleFile& m) { return add(m.path, m.name); });
}

std::optional<NamedSolver> builtin_solver(std::string_view name) {
    if (name == "z3") {
        return NamedSolver{.make = smt::make_z3_solver, .id = "z3 " + smt::z3_version()};
    }
    if (name == "cvc5" && !smt::cvc5_version().empty()) {
        return NamedSolver{.make = smt::make_cvc5_solver, .id = "cvc5 " + smt::cvc5_version()};
    }
    return std::nullopt;
}

NamedSolver solver_for(std::string_view name, const Toolchain& tools) {
    if (name == "z3") {
        return {.make = tools.solver, .id = cache_solver_id(tools)};
    }
    // keel.toml(5) refuses a solver keel is built without (D0001), so this one is there
    std::optional<NamedSolver> named = tools.solver_named(name);
    KEEL_ASSERT(named.has_value(), "keel.toml named a solver keel is built without");
    named->id = "keel " + std::string(version()) + ", " + named->id;
    return *std::move(named);
}

std::string cache_solver_id(const Toolchain& tools) {
    return "keel " + std::string(version()) + ", " + tools.solver_id();
}

} // namespace keel::driver
