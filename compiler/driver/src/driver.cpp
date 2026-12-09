// Includes its own public header first, which proves the header is self-contained.
#include "keel/driver.h"

#include "errors_manual.h"
#include "guide.h"

#include "audit.h"
#include "build.h"
#include "keel/diag.h"
#include "keel/doc.h"
#include "keel/erase.h"
#include "keel/fmt.h"
#include "keel/own.h"
#include "keel/parse.h"
#include "keel/smt.h"
#include "keel/support.h"
#include "manifest.h"
#include "project.h"
#include "std_sources.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace keel::driver {

namespace {

constexpr int kSuccess = static_cast<int>(ExitCode::Success);
constexpr int kSourceErrors = static_cast<int>(ExitCode::SourceErrors);
constexpr int kBadInvocation = static_cast<int>(ExitCode::BadInvocation);
constexpr unsigned kMaxSeeds = 64; // keel-prove(1) --stability
constexpr int kInternalError = static_cast<int>(ExitCode::InternalError);

// keel(1) DESCRIPTION, in its order. `wave` is each page's **Available** line.
constexpr std::array<Command, 12> kCommands{{
    {"new", "create a package", "W2", true},
    {"check", "parse, resolve, type-check, ownership-check", "W1", true},
    {"prove", "check + prove every obligation", "W1", true},
    {"build", "prove + compile to a binary", "W1", true},
    {"run", "build + execute", "W1", true},
    {"test", "prove + run `test` blocks", "W3", true},
    {"fmt", "format source", "W6", true},
    {"doc", "generate API docs", "W6", true},
    {"audit", "list trusted code", "W5", true},
    {"explain", "print a diagnostic's manual entry", "W2", true},
    {"lsp", "language server", "W6", true},
    {"guide", "print keel-agents(7)", "W6", true},
}};

constexpr std::array<std::string_view, 9> kGlobalOptions{
    "--diag", "--quiet", "--color", "--version", "--help", "-C", "-q", "-h", "--time-passes"};
constexpr std::array<std::string_view, 6> kCheckOptions{
    "--dump-tokens", "--dump-ast", "--dump-hir", "--dump-exec", "--dump-kir", "--stop-after"};
// keel-build(1): what it adds to keel-prove(1)'s options.
constexpr std::array<std::string_view, 5> kBuildOptions{"--release", "--emit", "-o", "--target",
                                                        "--paranoid"};
// keel-prove(1): the options it adds, and the wave of each one not built yet.
constexpr std::array<std::string_view, 9> kProveOptions{"--fail-fast", "--timeout",   "-j",
                                                        "--no-cache",  "--explain",   "--timings",
                                                        "--smt-out",   "--stability", "--cross"};
// Options that take a value, which may be the next word: `--timeout 500` is `--timeout=500`.
constexpr std::array<std::string_view, 10> kValueOptions{
    "--timeout", "-j", "--explain", "--smt-out", "--stability",
    "--cross",   "-o", "--emit",    "--target",  "--max-trusted"};
// keel-audit(1)'s options: it takes no dumps and no --stop-after.
constexpr std::array<std::string_view, 3> kAuditOptions{"--json", "--max-trusted", "--std"};

// The unique candidate closest to `word`, by the rule names in code use (keel-modules(7)): one edit
// for words of up to four characters, two for longer ones, and nothing on a tie.
std::optional<std::string_view> closest(std::string_view word,
                                        std::span<const std::string_view> candidates) {
    const std::size_t limit = word.size() <= 4 ? 1 : 2;
    std::size_t best = limit + 1;
    std::vector<std::string_view> at_best;
    for (const std::string_view c : candidates) {
        const std::size_t d = resolve::edit_distance(word, c);
        if (d > limit || d > best) {
            continue;
        }
        if (d < best) {
            best = d;
            at_best.clear();
        }
        at_best.push_back(c);
    }
    return at_best.size() == 1 ? std::optional(at_best[0]) : std::nullopt;
}

std::string did_you_mean(std::string_view word, std::span<const std::string_view> candidates) {
    const auto c = closest(word, candidates);
    return c ? "; did you mean `" + std::string(*c) + "`?" : "";
}

enum class Format : std::uint8_t { Human, Json, Sarif };
enum class Color : std::uint8_t { Auto, Always, Never };

enum class Dump : std::uint8_t { None, Tokens, Ast, Hir, Exec, Kir };

struct Options {
    Format format = Format::Human;
    Color color = Color::Auto;
    bool quiet = false;
    bool help = false;
    bool version = false;
    bool time_passes = false;
    std::filesystem::path dir; // -C; empty: the current directory
};

// What the command line says, before any command looks at it.
struct Invocation {
    Options opts;
    std::optional<std::string_view> command;
    std::vector<std::string_view> words;  // after the command: positionals
    std::optional<std::size_t> dashes_at; // how many words came before `--`, if one was given
    std::vector<std::string> options;     // after the command: options no one global claimed
};

class Driver {
  public:
    Driver(Io io, const Toolchain& tools) : io_(io), tools_(&tools) {}

    int run(std::span<const std::string_view> args) {
        std::optional<Invocation> inv = parse(args);
        if (!inv) {
            return kBadInvocation;
        }
        if (inv->opts.version) {
            *io_.out << "keel " << version() << " (z3 " << smt::z3_version();
            if (const std::string cvc5 = smt::cvc5_version(); !cvc5.empty()) {
                *io_.out << ", cvc5 " << cvc5; // KEEL-043: optional
            }
            *io_.out << ")\n";
            return kSuccess;
        }
        if (inv->command == "help") {
            return help(inv->words.empty() ? std::nullopt : std::optional(inv->words[0]), false);
        }
        if (!inv->command) {
            return help(std::nullopt, !inv->opts.help); // `keel` alone: usage on stderr, exit 2
        }
        const Command* cmd = find(*inv->command);
        if (cmd == nullptr) {
            return unknown_command(*inv->command);
        }
        if (inv->opts.help) {
            return help(cmd->name, false);
        }
        if (!cmd->implemented) {
            *io_.err << "keel " << cmd->name << ": not implemented yet (keel-" << cmd->name
                     << "(1), wave " << cmd->wave << ")\n"; // keel(1): names its wave
            return kBadInvocation;
        }
        if (inv->opts.format == Format::Sarif && !sarif_command(cmd->name)) {
            return fail("`--diag=sarif` is for `keel check`, `prove`, `build`, `fmt` and `doc`, "
                        "not `keel " +
                        std::string(cmd->name) + "`: " +
                        (cmd->name == "run" || cmd->name == "test"
                             ? "its program prints on stdout too"
                             : "it prints no diagnostics to put in a log") +
                        " (keel-diagnostics(5))");
        }
        if (cmd->name == "explain") {
            return explain_code(*inv);
        }
        if (cmd->name == "new") {
            return new_package(*inv);
        }
        if (cmd->name == "fmt") {
            return format_files(*inv);
        }
        if (cmd->name == "doc") {
            return document(*inv);
        }
        if (cmd->name == "lsp") {
            return serve(*inv);
        }
        if (cmd->name == "guide") {
            return guide(*inv);
        }
        return check(*inv);
    }

  private:
    // ---- --diag=sarif (keel-diagnostics(5) SARIF, KEEL-104)

    // The commands whose output is diagnostics only, so it can be one SARIF log.
    static bool sarif_command(std::string_view name) {
        return name == "check" || name == "prove" || name == "build" || name == "fmt" ||
               name == "doc";
    }

    // SRCROOT is the package's root when there is one (find_package found it), else the working
    // directory; a file is named relative to it, or by its absolute URI, or as std's.
    [[nodiscard]] SarifOptions sarif_options(const Options& o) const {
        std::error_code ec;
        const std::filesystem::path base = (o.dir.empty() ? std::filesystem::current_path(ec)
                                                          : std::filesystem::absolute(o.dir, ec))
                                               .lexically_normal();
        const std::filesystem::path root = root_.empty() ? base : root_;
        SarifOptions out;
        out.tool_version = std::string(version());
        out.docs_url = KEEL_DOCS_URL;
        out.root_uri = "file://" + uri_encode((root / "").generic_string());
        out.locate = [base, root](std::string_view path) {
            const std::filesystem::path p(path);
            std::error_code e;
            const bool from_std = std::any_of(std_sources().begin(), std_sources().end(),
                                              [&](const StdSource& s) { return s.path == path; }) &&
                                  !std::filesystem::exists(base / p, e);
            if (from_std) {
                return SarifArtifact{uri_encode(path), "KEELSTD"};
            }
            const std::filesystem::path abs = (p.is_absolute() ? p : base / p).lexically_normal();
            const std::filesystem::path rel = abs.lexically_relative(root);
            if (!rel.empty() && *rel.begin() != "..") {
                return SarifArtifact{uri_encode(rel.generic_string()), "SRCROOT"};
            }
            return SarifArtifact{"file://" + uri_encode(abs.generic_string()), ""};
        };
        return out;
    }

    // ---- keel guide (keel-agents(7), KEEL-105)

    [[nodiscard]] int guide(const Invocation& inv) const {
        if (!inv.options.empty() || !inv.words.empty()) {
            return fail("`keel guide` takes no arguments: it prints keel-agents(7)");
        }
        *io_.out << guide_text(agents_manual());
        return kSuccess;
    }

    // ---- keel lsp (keel-lsp(1), KEEL-102): the server is keel_lsp's, given by the Toolchain

    [[nodiscard]] int serve(const Invocation& inv) const {
        if (!inv.options.empty() || !inv.words.empty()) {
            return fail("`keel lsp` takes no arguments: the editor speaks to it on stdin");
        }
        if (!tools_->lsp || io_.in == nullptr) {
            return fail("this keel has no language server built in");
        }
        return tools_->lsp(*io_.in, *io_.out, *tools_);
    }

    // ---- keel explain CODE (keel-explain(1), KEEL-103)

    [[nodiscard]] int explain_code(const Invocation& inv) const {
        if (!inv.options.empty()) {
            return fail("unknown option `" + inv.options.front() + "` for `keel explain`");
        }
        if (inv.words.size() != 1) {
            return fail(inv.words.empty() ? "`keel explain` needs a code, such as `V0003`"
                                          : "`keel explain` takes one code");
        }
        std::string code(inv.words[0]);
        for (char& ch : code) { // `v0003` is `V0003`: codes are capitals, case is no mistake
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
        const auto entry = error_entry(errors_manual(), code);
        if (!entry) {
            std::vector<std::string_view> names;
            for (const Code c : all_codes()) {
                names.push_back(code_name(c));
            }
            return fail("no diagnostic code `" + std::string(inv.words[0]) + "`" +
                        did_you_mean(code, names));
        }
        if (inv.opts.format == Format::Json) {
            *io_.out << "{\"code\":" << json_string(entry->code)
                     << ",\"title\":" << json_string(entry->title)
                     << ",\"text\":" << json_string(entry->text) << "}\n";
            return kSuccess;
        }
        *io_.out << entry->code << ": " << entry->title << "\n\n" << entry->text;
        return kSuccess;
    }

    // ---- keel fmt (keel-fmt(1), KEEL-100)

    // keel-fmt(1)'s files: those named, every `.kl` under a directory named (not in dot
    // directories such as .keel), or with none named the package's; sorted. Nothing after saying
    // what is wrong.
    std::optional<std::vector<std::filesystem::path>> fmt_files(const Invocation& inv) {
        std::vector<std::filesystem::path> files;
        std::error_code ec;
        const auto collect = [&](const std::filesystem::path& dir) {
            for (auto it = std::filesystem::recursive_directory_iterator(dir, ec);
                 !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                const std::string name = it->path().filename().string();
                if (it->is_directory(ec) && name.starts_with('.')) {
                    it.disable_recursion_pending(); // .keel, .git
                } else if (it->is_regular_file(ec) && it->path().extension() == ".kl") {
                    files.push_back(it->path());
                }
            }
        };
        if (inv.words.empty()) {
            const std::optional<Package> package = find_package(inv.opts, nullptr);
            if (!package) {
                return std::nullopt;
            }
            collect(package->root);
        }
        for (const std::string_view w : inv.words) {
            const std::filesystem::path p = inv.opts.dir / std::filesystem::path(w);
            if (std::filesystem::is_directory(p, ec)) {
                collect(p);
            } else if (std::filesystem::exists(p, ec)) {
                files.push_back(p);
            } else {
                return fail_none("no such file or directory `" + std::string(w) + "`");
            }
        }
        std::sort(files.begin(), files.end());
        return files;
    }

    [[nodiscard]] int format_files(const Invocation& inv) {
        bool check = false;
        for (const std::string& a : inv.options) {
            if (a != "--check") {
                return fail("unknown option `" + a + "` for `keel fmt`" +
                            did_you_mean(name_of(a), std::array<std::string_view, 1>{"--check"}));
            }
            check = true;
        }
        const std::optional<std::vector<std::filesystem::path>> files = fmt_files(inv);
        if (!files) {
            return kBadInvocation;
        }
        if (check && inv.opts.format == Format::Sarif) {
            return fail("`keel fmt --check` prints file names, so it cannot be combined with "
                        "`--diag=sarif`");
        }
        // One log, or one JSON lines stream, for every file (keel-diagnostics(5), BUG-0055).
        if (inv.opts.format == Format::Sarif) {
            sarif_.emplace(sarif_options(inv.opts));
        } else if (inv.opts.format == Format::Json) {
            json_.emplace(std::string(version()));
        }
        int status = kSuccess;
        for (const std::filesystem::path& f : *files) {
            status = std::max(status, format_file(f, inv.opts, check));
        }
        if (sarif_) {
            *io_.out << sarif_->text();
            sarif_.reset();
        }
        if (json_) {
            *io_.out << json_->text();
            json_.reset();
        }
        return status;
    }

    // One file: 0 unchanged or written, 1 errors or (with --check) a change, 3 a formatting that
    // would not keep the program or its comments.
    [[nodiscard]] int format_file(const std::filesystem::path& path, const Options& o, bool check) {
        const std::string shown_as = shown(path, o.dir);
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            return fail("cannot read `" + shown_as + "`");
        }
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        SourceMap sources;
        const FileId file = sources.add(shown_as, text);
        Interner names;
        Arena arena;
        CollectingSink sink;
        const auto tokens = lex::lex(file, sources.text(file), names, sink);
        const ast::Module& m = parse::parse(file, tokens, names, arena, sink);
        if (sink.error_count() > 0) {
            render(sink, sources, o);
            return kSourceErrors;
        }
        const fmt::Formatted out = fmt::format(m, names, sources.text(file), file);
        if (!out.misplaced.empty()) {
            for (const Span& sp : out.misplaced) {
                sink.report(
                    Diagnostic(Code::F0001, sp, "keel fmt has no place for this comment")
                        .with_help("move it above the statement or item it is about, or to the "
                                   "end of its last line (keel-fmt(1) rule 16)"));
            }
            render(sink, sources, o);
            return kSourceErrors;
        }
        if (const std::string why = unfaithful(text, out.text, m, names); !why.empty()) {
            *io_.err << "keel: internal error: formatting `" << shown_as << "` would " << why
                     << "; it is left as it is. Please report it (keel-fmt(1)).\n";
            return kInternalError;
        }
        if (out.text == text) {
            return kSuccess;
        }
        if (check) {
            *io_.out << shown_as << "\n";
            return kSourceErrors;
        }
        std::ofstream to(path, std::ios::binary | std::ios::trunc);
        to << out.text;
        if (!to) {
            return fail("cannot write `" + shown_as + "`");
        }
        return kSuccess;
    }

    // Why `formatted` is not `original` laid out again, or "" when it is: it must parse without
    // errors to the same tree, hold the same comments in the same order, and format to itself.
    static std::string unfaithful(const std::string& original, const std::string& formatted,
                                  const ast::Module& m, const Interner& names) {
        SourceMap sources;
        const FileId file = sources.add("formatted.kl", formatted);
        Interner names2;
        Arena arena;
        CollectingSink sink;
        const auto tokens = lex::lex(file, sources.text(file), names2, sink);
        const ast::Module& again = parse::parse(file, tokens, names2, arena, sink);
        if (sink.error_count() > 0) {
            return "not parse";
        }
        if (fmt::structure(again, names2) != fmt::structure(m, names)) {
            return "change the program";
        }
        const auto texts = [](const std::string& src, FileId f) {
            std::vector<std::string> out;
            for (const lex::Comment& c : lex::comments(f, src)) {
                std::string t = src.substr(c.span.lo, c.span.len());
                while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '\r')) {
                    t.pop_back();
                }
                out.push_back(t);
            }
            return out;
        };
        if (texts(original, FileId{}) != texts(formatted, file)) {
            return "lose or reorder a comment";
        }
        if (fmt::format(again, names2, sources.text(file), file).text != formatted) {
            return "not be stable (formatting it again changes it)";
        }
        return {};
    }

    // ---- keel doc (keel-doc(1), KEEL-101)

    struct DocRequest {
        bool all = false;     // --private
        bool std_lib = false; // --std
        bool open = false;    // --open
        std::optional<std::filesystem::path> out_dir;
    };

    // keel doc's options, or nothing after saying what is wrong.
    std::optional<DocRequest> doc_request(const Invocation& inv) {
        DocRequest r;
        for (const std::string& a : inv.options) {
            if (a == "--private") {
                r.all = true;
            } else if (a == "--std") {
                r.std_lib = true;
            } else if (a == "--open") {
                r.open = true;
            } else if (a.starts_with("-o=")) {
                r.out_dir = inv.opts.dir / std::filesystem::path(a.substr(3));
            } else {
                (void)fail(a == "-o" ? std::string("`-o` needs a directory")
                                     : "unknown option `" + a + "` for `keel doc`" +
                                           did_you_mean(name_of(a),
                                                        std::array<std::string_view, 4>{
                                                            "--private", "--std", "--open", "-o"}));
                return std::nullopt;
            }
        }
        if (r.open && inv.opts.format == Format::Sarif) {
            (void)fail("`keel doc --open` may print the index's path, so it cannot be combined "
                       "with `--diag=sarif`");
            return std::nullopt;
        }
        if (inv.words.size() > 1 || (r.std_lib && !inv.words.empty())) {
            (void)fail(r.std_lib
                           ? "`keel doc --std` documents std, so it takes no file or directory"
                           : "`keel doc` takes one file or package directory");
            return std::nullopt;
        }
        return r;
    }

    // The modules to document, read into `ctx`; their title and default directory into `options`
    // and `dir`. False after saying what is wrong.
    bool doc_units(const Invocation& inv, bool std_lib, CompilerContext& ctx,
                   std::vector<doc::Unit>& units, doc::Options& options,
                   std::filesystem::path& dir) {
        std::error_code ec;
        if (std_lib) {
            options.title = "std";
            for (const StdSource& src : std_sources()) {
                const FileId f = ctx.sources.add(std::string(src.path), std::string(src.text));
                units.push_back(
                    {std::string(src.module), std::string(src.module), f, nullptr, true});
            }
            return true;
        }
        const std::string_view given = inv.words.empty() ? "" : inv.words[0];
        const std::filesystem::path path = inv.opts.dir / std::filesystem::path(given);
        if (!given.empty() && !std::filesystem::is_directory(path, ec)) {
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                (void)fail("cannot read `" + std::string(given) + "`");
                return false;
            }
            const std::string stem = std::filesystem::path(given).stem().string();
            options.title = stem;
            const FileId f = ctx.sources.add(std::string(given),
                                             std::string(std::istreambuf_iterator<char>(in), {}));
            units.push_back({stem, stem, f, nullptr, false});
            return true;
        }
        const std::optional<Package> package =
            find_package(inv.opts, given.empty() ? nullptr : &path);
        if (!package) {
            return false;
        }
        options.title = package->manifest.name;
        dir = package->root / ".keel" / "doc";
        std::ifstream in(package->source, std::ios::binary);
        if (!in) {
            (void)fail("cannot read `" + shown(package->source, inv.opts.dir) + "`");
            return false;
        }
        ctx.file = ctx.sources.add(shown(package->source, inv.opts.dir),
                                   std::string(std::istreambuf_iterator<char>(in), {}));
        ctx.units.push_back({"", ctx.file, {}, nullptr});
        if (!modules(ctx, package->source, inv.opts)) {
            return false;
        }
        const std::string stem = package->source.stem().string();
        for (const CompilerContext::Unit& u : ctx.units) {
            const std::string name = u.name.empty() ? stem : u.name;
            units.push_back({name, name, u.file, nullptr, false});
        }
        return true;
    }

    [[nodiscard]] int document(const Invocation& inv) {
        const std::optional<DocRequest> r = doc_request(inv);
        if (!r) {
            return kBadInvocation;
        }
        CompilerContext ctx;
        std::vector<doc::Unit> units;
        doc::Options options;
        options.private_items = r->all;
        std::filesystem::path dir = inv.opts.dir / ".keel" / "doc";
        if (!doc_units(inv, r->std_lib, ctx, units, options, dir)) {
            return kBadInvocation;
        }
        CollectingSink sink;
        for (doc::Unit& u : units) {
            const auto tokens = lex::lex(u.file, ctx.sources.text(u.file), ctx.names, sink);
            u.module = &parse::parse(u.file, tokens, ctx.names, ctx.arena, sink);
        }
        if (sink.error_count() > 0) {
            render(sink, ctx.sources, inv.opts);
            return kSourceErrors;
        }
        if (r->out_dir) {
            dir = *r->out_dir;
        }
        return write_pages(doc::render(units, ctx.names, ctx.sources, options), dir, r->open,
                           inv.opts);
    }

    int write_pages(const std::vector<doc::Page>& pages, const std::filesystem::path& dir,
                    bool open, const Options& o) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        for (const doc::Page& p : pages) {
            std::ofstream to(dir / p.file, std::ios::binary | std::ios::trunc);
            to << p.text;
            if (!to) {
                return fail("cannot write `" + shown(dir / p.file, o.dir) + "`");
            }
        }
        const std::filesystem::path index = dir / "index.html";
        if (open) {
#ifdef __APPLE__
            const std::string opener = "open";
#else
            const std::string opener = "xdg-open";
#endif
            const std::string command =
                opener + " '" + index.string() + "' > /dev/null 2>&1"; // NOLINT(cert-env33-c)
            if (std::system(command.c_str()) != 0) { // NOLINT(concurrency-mt-unsafe)
                *io_.out << shown(index, o.dir) << "\n";
            }
        }
        return kSuccess;
    }

    // ---- The command line

    std::optional<Invocation> parse(std::span<const std::string_view> args) {
        Invocation inv;
        bool only_words = false; // after `--`
        for (std::size_t i = 0; i < args.size(); ++i) {
            const std::string_view a = args[i];
            if (only_words || !a.starts_with('-') || a == "-") {
                if (inv.command) {
                    inv.words.push_back(a);
                } else {
                    inv.command = a;
                }
                continue;
            }
            if (a == "--") {
                if (!only_words) {
                    inv.dashes_at = inv.words.size();
                }
                only_words = true;
                continue;
            }
            const Claim claim = global(args, i, inv.opts);
            if (claim == Claim::Refused) {
                return std::nullopt;
            }
            if (claim == Claim::Taken) {
                continue;
            }
            if (!inv.command) {
                return fail_none("unknown option `" + std::string(a) + "`" +
                                 did_you_mean(name_of(a), kGlobalOptions));
            }
            const bool takes_value =
                std::find(kValueOptions.begin(), kValueOptions.end(), a) != kValueOptions.end();
            if (takes_value && i + 1 < args.size()) {
                inv.options.push_back(std::string(a) + "=" + std::string(args[++i]));
            } else {
                inv.options.emplace_back(a); // the command's to judge
            }
        }
        return inv;
    }

    enum class Claim : std::uint8_t { Taken, NotGlobal, Refused };

    // args[i] as a global option (keel(1) OPTIONS); `-C` also takes args[i + 1].
    Claim global(std::span<const std::string_view> args, std::size_t& i, Options& o) {
        const std::string_view a = args[i];
        const auto taken = [](bool ok) { return ok ? Claim::Taken : Claim::Refused; };
        if (a == "--version") {
            o.version = true;
        } else if (a == "-h" || a == "--help") {
            o.help = true;
        } else if (a == "-q" || a == "--quiet") {
            o.quiet = true;
        } else if (a == "--time-passes") {
            o.time_passes = true;
        } else if (a == "-C") {
            if (i + 1 == args.size()) {
                return taken(refuse("`-C` needs a directory"));
            }
            o.dir /= std::filesystem::path(args[++i]);
            std::error_code ec;
            if (!std::filesystem::is_directory(o.dir, ec)) { // keel(1): an existing directory
                return taken(refuse("`-C`: no such directory `" + o.dir.string() + "`"));
            }
        } else if (a.starts_with("--diag=") || a == "--diag") {
            return taken(diag_format(a, o));
        } else if (a.starts_with("--color=") || a == "--color") {
            return taken(color(a, o));
        } else {
            return Claim::NotGlobal;
        }
        return Claim::Taken;
    }

    static std::string_view name_of(std::string_view option) {
        return option.substr(0, option.find('='));
    }

    bool diag_format(std::string_view a, Options& o) {
        const std::string_view v = a.size() > 7 ? a.substr(7) : "";
        if (v == "human") {
            o.format = Format::Human;
        } else if (v == "json") {
            o.format = Format::Json;
        } else if (v == "sarif") {
            o.format = Format::Sarif;
        } else {
            return refuse("`--diag` takes `human`, `json` or `sarif`, not `" + std::string(v) +
                          "`");
        }
        return true;
    }

    bool color(std::string_view a, Options& o) {
        const std::string_view v = a.size() > 8 ? a.substr(8) : "";
        if (v == "auto") {
            o.color = Color::Auto;
        } else if (v == "always") {
            o.color = Color::Always;
        } else if (v == "never") {
            o.color = Color::Never;
        } else {
            return refuse("`--color` takes `auto`, `always` or `never`, not `" + std::string(v) +
                          "`");
        }
        return true;
    }

    static const Command* find(std::string_view name) {
        const auto* it = std::find_if(kCommands.begin(), kCommands.end(),
                                      [&](const Command& c) { return c.name == name; });
        return it == kCommands.end() ? nullptr : &*it;
    }

    int unknown_command(std::string_view word) {
        std::vector<std::string_view> names{"help"};
        for (const Command& c : kCommands) {
            names.push_back(c.name);
        }
        return fail("unknown command `" + std::string(word) + "`" + did_you_mean(word, names) +
                    (closest(word, names) ? "" : " (`keel --help` lists them)"));
    }

    [[nodiscard]] int fail(const std::string& message) const {
        *io_.err << "keel: " << message << '\n';
        return kBadInvocation;
    }
    std::nullopt_t fail_none(const std::string& message) {
        (void)fail(message);
        return std::nullopt;
    }
    bool refuse(const std::string& message) {
        (void)fail(message);
        return false;
    }

    // ---- Help

    int help(std::optional<std::string_view> topic, bool to_stderr) {
        std::ostream& o = to_stderr ? *io_.err : *io_.out;
        if (!topic) {
            o << "usage: keel <command> [options] [file]\n"
                 "       keel --version | --help | help <command>\n\ncommands:\n";
            for (const Command& c : kCommands) {
                o << "  " << c.name << std::string(10 - c.name.size(), ' ') << c.summary
                  << (c.implemented ? "" : "  (" + std::string(c.wave) + ")") << '\n';
            }
            o << "\noptions:\n"
                 "  --diag=human|json|sarif   diagnostic format (default human)\n"
                 "  -q, --quiet               only print errors\n"
                 "  --color=auto|always|never colour output (default auto)\n"
                 "  -C <dir>                  run as if started in <dir>\n"
                 "  --version                 print the keel and Z3 versions\n"
                 "  -h, --help                print this, or a command's usage\n"
                 "\nA command in brackets is not implemented yet; the bracket names its wave.\n"
                 "See keel(1).\n";
            return to_stderr ? kBadInvocation : kSuccess;
        }
        const Command* cmd = find(*topic);
        if (cmd == nullptr) {
            return unknown_command(*topic);
        }
        if (cmd->name == "check") {
            o << "usage: keel check [options] <file.kl>\n\n"
                 "  --dump-tokens             print the tokens; stop after lexing\n"
                 "  --dump-ast                print the syntax tree; stop after parsing\n"
                 "  --dump-hir                print the HIR of a program with no errors\n"
                 "  --stop-after=lex|parse|resolve|types\n"
                 "                            run the stages up to this one\n"
                 "\nSee keel-check(1).\n";
        } else if (cmd->name == "audit") {
            o << "usage: keel audit [options] [file.kl | package-dir]\n"
                 "       keel audit --std [options]\n\n"
                 "  --json                    print the report as JSON\n"
                 "  --max-trusted <percent>   exit 1 if more of the code lines are trusted\n"
                 "  --std                     audit all of std\n"
                 "\nSee keel-audit(1).\n";
        } else if (cmd->name == "fmt") {
            o << "usage: keel fmt [--check] [file.kl | dir]...\n\n"
                 "  --check                   write nothing; list the files that would change,\n"
                 "                            and exit 1 if there is one\n"
                 "\nWith no paths, the package. See keel-fmt(1).\n";
        } else if (cmd->name == "doc") {
            o << "usage: keel doc [options] [file.kl | package-dir]\n"
                 "       keel doc --std [options]\n\n"
                 "  -o <dir>                  write the pages there (default .keel/doc)\n"
                 "  --private                 document every item, marking the private ones\n"
                 "  --std                     document the standard library\n"
                 "  --open                    open index.html in a browser\n"
                 "\nSee keel-doc(1).\n";
        } else if (cmd->name == "lsp") {
            o << "usage: keel lsp\n\n"
                 "  the language server: an editor speaks the Language Server Protocol to it\n"
                 "  on stdin and stdout\n"
                 "\nSee keel-lsp(1).\n";
        } else if (cmd->name == "test") {
            o << "usage: keel test [options] [file.kl | package-dir] [filter]\n\n  " << cmd->summary
              << "\n\nSee keel-test(1).\n";
        } else if (cmd->name == "prove" || cmd->name == "build" || cmd->name == "run") {
            o << "usage: keel " << cmd->name << " [options] <file.kl>"
              << (cmd->name == "run" ? " [args...]" : "") << "\n\n  " << cmd->summary
              << "\n\nSee keel-" << cmd->name << "(1).\n";
        } else {
            o << "usage: keel " << cmd->name << " ...: " << cmd->summary
              << "\nNot implemented yet (wave " << cmd->wave << "). See keel-" << cmd->name
              << "(1).\n";
        }
        return kSuccess;
    }

    // ---- keel check

    struct CheckOptions {
        Stage stop = Stage::Own; // keel-check(1): through the ownership checker
        bool stop_given = false;
        Dump dump = Dump::None;
        bool prove = false; // `keel prove` (and build, run): the prove pass after the front end
        proof::Options proof;
        bool no_cache = false;     // --no-cache
        std::string cross;         // --cross <solver> (KEEL-043)
        std::string solver = "z3"; // keel.toml's proof.solver
        bool timings = false;      // --timings
        std::string explain;       // --explain <fn>
        std::string smt_out;       // --smt-out <dir>
        bool build = false;        // `keel build`, `keel run`: erase, emit C, compile
        bool run = false;          // `keel run`: then execute
        bool release = false;
        bool paranoid = false; // keel-build(1) PARANOID (KEEL-059)
        bool test = false;     // `keel test`: build the test blocks' harness, then run it
        std::string filter;    // keel test: the names to run contain this
        bool emit_c = false;
        std::string output; // -o
        std::string command;
        std::string target = "native";     // --target, else keel.toml's build.target (TARGETS)
        std::optional<double> max_trusted; // keel audit --max-trusted, a percentage
        bool timeout_given = false; // --timeout: keel.toml's proof.timeout_ms gives way to it
        bool jobs_given = false;    // -j: likewise proof.jobs
        bool target_given = false;  // --target: likewise build.target
        bool audit = false;         // keel audit (keel-audit(1))
        bool audit_json = false;    // keel audit --json
        bool audit_std = false;     // keel audit --std
    };

    // Where a command's work goes and how it builds: a file's are the defaults; a package's come
    // from its root and keel.toml (keel.toml(5) FINDING THE PACKAGE).
    struct Target {
        std::filesystem::path state;   // the .keel directory: build/ and cache/ under it
        std::string name;              // the program's name
        std::optional<std::string> cc; // build.cc
        std::optional<int> opt;        // build.opt
        std::optional<std::filesystem::path> linker_script; // build.linker_script, from the root
        std::optional<std::filesystem::path> boot;          // build.boot, likewise
        std::size_t first_arg = 1; // keel run: the program's arguments start at this word
        bool package = false;      // paths are printed relative to the current directory
    };

    std::optional<CheckOptions> check_options(const Invocation& inv, std::string_view command) {
        CheckOptions c;
        c.command = std::string(command);
        c.test = command == "test";
        c.run = command == "run" || c.test;
        c.build = c.run || command == "build";
        c.prove = c.build || command == "prove";
        c.audit = command == "audit";
        if (c.prove) {
            c.stop = c.build ? Stage::Codegen : Stage::Prove;
        }
        for (const std::string& option : inv.options) {
            const std::string_view a = option;
            bool ok = true;
            const bool known = (c.prove && prove_option(a, c, ok)) ||
                               (c.build && build_option(a, c, ok)) ||
                               (c.audit ? audit_option(a, c, ok) : check_option(a, c, ok));
            const bool build_only = c.run && std::find(kBuildOptions.begin(), kBuildOptions.end(),
                                                       name_of(a)) != kBuildOptions.end();
            if (!known && build_only) { // keel-run(1), keel-test(1): build's options are its own
                ok = refuse("`" + std::string(name_of(a)) + "` is for `keel build`, not `keel " +
                            std::string(command) + "`");
            } else if (!known) {
                ok = refuse("unknown option `" + std::string(a) + "` for `keel " +
                            std::string(command) + "`" + did_you_mean(name_of(a), known_for(c)));
            }
            if (!ok) {
                return std::nullopt;
            }
        }
        return settle(c, inv.opts) ? std::optional(c) : std::nullopt;
    }

    // keel-audit(1)'s options. True when `a` is one of them (`ok`: whether it was valid).
    bool audit_option(std::string_view a, CheckOptions& c, bool& ok) {
        if (a == "--json") {
            c.audit_json = true;
            return true;
        }
        if (a == "--std") {
            c.audit_std = true;
            return true;
        }
        if (name_of(a) != "--max-trusted") {
            return false;
        }
        const std::string_view v =
            a.substr(a.find('=') == std::string_view::npos ? a.size() : a.find('=') + 1);
        double p = -1;
        const auto [end, err] = std::from_chars(v.data(), v.data() + v.size(), p);
        ok = (err == std::errc() && end == v.data() + v.size() && p >= 0 && p <= 100) ||
             refuse("`--max-trusted` takes a percentage from 0 to 100, not `" + std::string(v) +
                    "`");
        c.max_trusted = p;
        return true;
    }

    // keel-check(1)'s options: the dumps and --stop-after. True when `a` is one of them.
    bool check_option(std::string_view a, CheckOptions& c, bool& ok) {
        static constexpr std::array<std::pair<std::string_view, Dump>, 5> kDumps{{
            {"--dump-tokens", Dump::Tokens},
            {"--dump-ast", Dump::Ast},
            {"--dump-hir", Dump::Hir},
            {"--dump-exec", Dump::Exec},
            {"--dump-kir", Dump::Kir},
        }};
        for (const auto& [flag, d] : kDumps) {
            if (a == flag) {
                ok = c.dump == Dump::None ||
                     refuse("give one `--dump-*` option, not two (`" + std::string(a) + "`)");
                c.dump = d;
                return true;
            }
        }
        if (a.starts_with("--stop-after=")) {
            ok = stop_after(a.substr(13), c);
            return true;
        }
        return false;
    }

    // Every option a command takes, for did-you-mean.
    static std::vector<std::string_view> known_for(const CheckOptions& c) {
        std::vector<std::string_view> all(kCheckOptions.begin(), kCheckOptions.end());
        if (c.audit) {
            all.assign(kAuditOptions.begin(), kAuditOptions.end());
        }
        all.insert(all.end(), kGlobalOptions.begin(), kGlobalOptions.end());
        if (c.prove) {
            all.insert(all.end(), kProveOptions.begin(), kProveOptions.end());
        }
        if (c.build) {
            all.insert(all.end(), kBuildOptions.begin(), kBuildOptions.end());
        }
        return all;
    }

    // keel-prove(1)'s own options. True when `a` is one of them (`ok`: whether it was valid).
    // A whole positive decimal number.
    static std::optional<unsigned> positive(std::string_view v) {
        unsigned n = 0;
        const auto [end, err] = std::from_chars(v.data(), v.data() + v.size(), n);
        if (err != std::errc() || end != v.data() + v.size() || n == 0) {
            return std::nullopt;
        }
        return n;
    }

    bool prove_option(std::string_view a, CheckOptions& c, bool& ok) {
        if (a == "--fail-fast") {
            c.proof.fail_fast = true;
            return true;
        }
        if (a == "--no-cache") {
            c.no_cache = true;
            return true;
        }
        if (a == "--timings") {
            c.timings = true;
            return true;
        }
        if (name_of(a) == "--explain" || name_of(a) == "--smt-out") {
            const std::string_view n = name_of(a);
            const std::string_view v = a.size() > n.size() + 1 ? a.substr(n.size() + 1) : "";
            ok = !v.empty() || refuse("`" + std::string(n) + "` needs " +
                                      (n == "--explain" ? "a function name" : "a directory"));
            (n == "--explain" ? c.explain : c.smt_out) = std::string(v);
            return true;
        }
        if (name_of(a) == "--timeout") {
            const std::string_view v = a.size() > 10 ? a.substr(10) : "";
            const auto ms = positive(v);
            ok = ms.has_value() ||
                 refuse("`--timeout` takes a number of milliseconds, not `" + std::string(v) + "`");
            if (ms) {
                c.proof.limits.timeout = std::chrono::milliseconds(*ms);
                c.timeout_given = true;
            }
            return true;
        }
        if (a.starts_with("-j")) { // -j4, -j=4, and -j 4 (joined to -j=4)
            std::string_view v = a.substr(2);
            if (v.starts_with("=")) {
                v.remove_prefix(1);
            }
            const auto n = positive(v);
            ok = n.has_value() ||
                 refuse("`-j` takes a number of workers, at least 1, not `" + std::string(v) + "`");
            c.proof.jobs = n.value_or(0);
            c.jobs_given = true;
            return true;
        }
        return solver_option(a, c, ok);
    }

    // keel-prove(1) STABILITY and CROSS-CHECKING (KEEL-043): --stability <n>, --cross <solver>.
    bool solver_option(std::string_view a, CheckOptions& c, bool& ok) {
        if (name_of(a) == "--stability") {
            const std::string_view v = a.size() > 12 ? a.substr(12) : "";
            const std::optional<unsigned> n = positive(v);
            const unsigned seeds = n.value_or(0);
            ok = (seeds != 0 && seeds <= kMaxSeeds) ||
                 refuse("`--stability` takes a number of seeds, 1 to 64, not `" + std::string(v) +
                        "`");
            c.proof.stability = ok ? seeds : 0;
            return true;
        }
        if (name_of(a) == "--cross") {
            c.cross = a.size() > 8 ? std::string(a.substr(8)) : "";
            ok = c.cross == "z3" || c.cross == "cvc5" ||
                 refuse("`--cross` takes a solver, z3 or cvc5, not `" + c.cross + "`");
            ok = ok && (tools_->solver_named(c.cross) ||
                        refuse("`--cross " + c.cross + "`: this keel is built without " + c.cross +
                               " (`keel --version` names the solvers it has)"));
            return true;
        }
        return false;
    }

    // keel-build(1)'s options (keel-run(1) takes --release and --paranoid only). True when `a` is
    // one of them.
    bool build_option(std::string_view a, CheckOptions& c, bool& ok) {
        const std::string_view n = name_of(a);
        const std::string_view v = a.size() > n.size() + 1 ? a.substr(n.size() + 1) : "";
        if (a == "--release") {
            c.release = true;
            return true;
        }
        if (a == "--paranoid") {
            c.paranoid = true;
            return true;
        }
        if (c.run) {
            return false; // the rest are build's own
        }
        if (n == "--emit") {
            ok = v == "c" || refuse("`--emit` takes `c`, not `" + std::string(v) + "`");
            c.emit_c = ok;
        } else if (n == "-o") {
            ok = !v.empty() || refuse("`-o` needs a file");
            c.output = std::string(v);
        } else if (n == "--target") { // keel-build(1) TARGETS
            ok = v == "native" || v == "freestanding-x86_64" || v == "freestanding-riscv64" ||
                 refuse("unknown target `" + std::string(v) +
                        "`; the targets are native, freestanding-x86_64 and "
                        "freestanding-riscv64");
            c.target = std::string(v);
            c.target_given = true;
        } else {
            return false;
        }
        return true;
    }

    bool stop_after(std::string_view v, CheckOptions& c) {
        static constexpr std::array<std::pair<std::string_view, Stage>, 4> kStages{
            {{"lex", Stage::Lex},
             {"parse", Stage::Parse},
             {"resolve", Stage::Resolve},
             {"types", Stage::Types}}};
        for (const auto& [name, stage] : kStages) {
            if (v == name) {
                c.stop = stage;
                c.stop_given = true;
                return true;
            }
        }
        return refuse("`--stop-after` takes `lex`, `parse`, `resolve` or `types`, not `" +
                      std::string(v) + "`");
    }

    // The combinations keel-check(1) rules out, and what a dump implies.
    bool settle(CheckOptions& c, const Options& o) {
        if (c.dump != Dump::None && o.format != Format::Human) {
            return refuse("a `--dump-*` option prints text, so it cannot be combined with "
                          "`--diag=" +
                          std::string(o.format == Format::Json ? "json" : "sarif") + "`");
        }
        if (!c.explain.empty() && o.format == Format::Sarif) {
            return refuse("`--explain` prints on stdout, which `--diag=sarif`'s log is all of");
        }
        if (c.dump == Dump::Hir || c.dump == Dump::Exec || c.dump == Dump::Kir) {
            if (c.stop_given) {
                return refuse("`--dump-hir`, `--dump-exec` and `--dump-kir` run every stage, so "
                              "they cannot be "
                              "combined with `--stop-after`");
            }
            return true;
        }
        Stage needs = Stage::Lower; // the last stage the dump reads
        if (c.dump == Dump::Tokens) {
            needs = Stage::Lex;
        } else if (c.dump == Dump::Ast) {
            needs = Stage::Parse;
        }

        if (c.dump != Dump::None && !c.stop_given) {
            c.stop = needs;
        } else if (c.dump != Dump::None && c.stop < needs) {
            return refuse(std::string(c.dump == Dump::Tokens ? "`--dump-tokens`" : "`--dump-ast`") +
                          " needs a stage that `--stop-after` stops before");
        }
        return true;
    }

    int check(const Invocation& inv) {
        const std::string_view command = inv.command.value_or("check");
        const std::optional<CheckOptions> c = check_options(inv, command);
        if (!c) {
            return kBadInvocation;
        }
        std::error_code ec;
        CheckOptions options = *c;
        if (options.audit_std) {
            return audit_std(options, inv);
        }
        Target target;
        target.state = inv.opts.dir / ".keel";
        std::string_view given;
        if (!target_word(inv, command, options, given, target.first_arg)) {
            return kBadInvocation;
        }
        const bool path_given = !given.empty();
        const std::filesystem::path path = inv.opts.dir / std::filesystem::path(given);
        std::string display(given);
        std::filesystem::path source = path;
        if (!path_given || std::filesystem::is_directory(path, ec)) {
            std::optional<Package> package = find_package(inv.opts, path_given ? &path : nullptr);
            if (!package) {
                return kBadInvocation;
            }
            apply(package->manifest, package->root, options, target);
            target.state = package->root / ".keel";
            target.package = true;
            source = package->source;
            display = shown(source, inv.opts.dir);
        } else {
            target.name = std::filesystem::path(given).stem().string();
        }
        if (options.run && freestanding(options.target)) { // keel-build(1) TARGETS
            (void)refuse("`keel " + std::string(command) + "` needs a native target, not `" +
                         options.target + "`: build it with `keel build`");
            return kBadInvocation;
        }
        std::ifstream in(source, std::ios::binary);
        if (!in) {
            return fail("cannot read `" + display + "`");
        }
        CompilerContext ctx;
        ctx.file = ctx.sources.add(display, std::string(std::istreambuf_iterator<char>(in), {}));
        ctx.units.push_back({"", ctx.file, {}, nullptr});
        if (target.package && !modules(ctx, source, inv.opts)) {
            return kBadInvocation;
        }
        const int code = compile(ctx, options, inv.opts, target);
        if (code == kSuccess && options.audit) {
            return audit(ctx, options, target.name);
        }
        if (code != kSuccess || !options.build) {
            return code;
        }
        return link(ctx, options, inv, target);
    }

    // ---- keel audit (keel-audit(1), KEEL-087)

    // --std: a root that uses every std module, checked, then audited without it.
    int audit_std(const CheckOptions& options, const Invocation& inv) {
        if (!inv.words.empty()) {
            (void)refuse("`keel audit --std` audits std, so it takes no file or directory");
            return kBadInvocation;
        }
        std::string root;
        for (const StdSource& s : std_sources()) { // the prelude's are every program's anyway
            if (s.module != "std.core" && s.module != "std.option" && s.module != "std.result") {
                root += "use " + std::string(s.module) + "\n";
            }
        }
        CompilerContext ctx;
        ctx.file = ctx.sources.add("<std>", std::move(root));
        ctx.units.push_back({"", ctx.file, {}, nullptr});
        Target target;
        target.state = inv.opts.dir / ".keel";
        const int code = compile(ctx, options, inv.opts, target);
        return code == kSuccess ? audit(ctx, options, "std") : code;
    }

    [[nodiscard]] int audit(const CompilerContext& ctx, const CheckOptions& options,
                            const std::string& name) const {
        const Audit a = collect_audit(ctx, name, options.audit_std);
        *io_.out << (options.audit_json ? audit_json(a) : audit_text(a));
        const AuditPart& part = options.audit_std ? a.stdlib : a.program;
        if (options.max_trusted && part.percent() > *options.max_trusted) {
            *io_.err << "keel audit: " << (options.audit_std ? "std" : name)
                     << "'s trusted lines are " << part.trusted_lines << " of " << part.code_lines
                     << " code lines (" << percent_text(part.percent())
                     << "%), more than --max-trusted " << options.max_trusted.value() << "%\n";
            return static_cast<int>(ExitCode::SourceErrors);
        }
        return kSuccess;
    }

    // The file or package a command works on, from its words: `given` (empty for the package
    // found from the current directory), and where a program's own arguments start.
    bool target_word(const Invocation& inv, std::string_view command, CheckOptions& c,
                     std::string_view& given, std::size_t& first_arg) {
        if (c.test) {
            first_arg = inv.words.size(); // a test program takes no arguments
            return test_words(inv, c, given);
        }
        // A path is the first word, unless `--` came first (`keel run -- args`: a package).
        const bool path_given = !inv.words.empty() && inv.dashes_at.value_or(1) > 0;
        if (inv.words.size() > (path_given ? 1U : 0U) && command != "run") {
            return refuse("`keel " + std::string(command) +
                          "` takes one file or package until modules can span files (KEEL-025)");
        }
        given = path_given ? inv.words[0] : std::string_view();
        first_arg = path_given ? 1 : 0;
        return true;
    }

    // keel-test(1): a word that ends in `.kl` or names a directory is the target, the other the
    // filter; at most one of each.
    bool test_words(const Invocation& inv, CheckOptions& c, std::string_view& path) {
        bool filtered = false;
        for (const std::string_view w : inv.words) {
            std::error_code ec;
            const bool is_path =
                w.ends_with(".kl") || std::filesystem::is_directory(inv.opts.dir / w, ec);
            if (is_path && path.empty()) {
                path = w;
            } else if (!is_path && !filtered) {
                c.filter = std::string(w);
                filtered = true;
            } else {
                return refuse("`keel test` takes one file or package and one filter, not `" +
                              std::string(w) + "` too");
            }
        }
        return true;
    }

    // ---- Packages (keel.toml(5), KEEL-055)

    // Every other `.kl` file under the root's `src/` is a module named by its path
    // (keel-modules(7)): `src/net/ipv4.kl` is `net.ipv4`. In path order, so the result does not
    // depend on the order the file system lists them.
    bool modules(CompilerContext& ctx, const std::filesystem::path& root, const Options& o) const {
        std::filesystem::path bad;
        std::string part;
        const std::optional<std::vector<ModuleFile>> found = module_files(root, bad, part);
        if (!found) {
            static_cast<void>(fail("`" + shown(bad, o.dir) + "` is not a module: `" + part +
                                   "` is not a name (keel-modules(7))"));
            return false;
        }
        for (const ModuleFile& m : *found) {
            std::ifstream in(m.path, std::ios::binary);
            if (!in) {
                static_cast<void>(fail("cannot read `" + shown(m.path, o.dir) + "`"));
                return false;
            }
            const FileId file = ctx.sources.add(
                shown(m.path, o.dir), std::string(std::istreambuf_iterator<char>(in), {}));
            ctx.units.push_back({m.name, file, {}, nullptr});
        }
        return true;
    }

    struct Package {
        std::filesystem::path root;
        std::filesystem::path source; // src/main.kl, else src/lib.kl
        Manifest manifest;
    };

    // `p` as the user would name it from `dir`: relative when that is shorter to read.
    static std::string shown(const std::filesystem::path& p, const std::filesystem::path& dir) {
        std::error_code ec;
        const std::filesystem::path base =
            dir.empty() ? std::filesystem::current_path(ec) : std::filesystem::absolute(dir, ec);
        const std::filesystem::path rel =
            std::filesystem::absolute(p, ec).lexically_proximate(base);
        return ec || rel.empty() ? p.string() : rel.string();
    }

    // The package `dir` names (it must hold keel.toml), or with no `dir` the nearest keel.toml
    // from the current directory up. Reports D0001 to D0003 or one `keel:` line, and returns
    // nothing, on any problem.
    std::optional<Package> find_package(const Options& o, const std::filesystem::path* dir) {
        std::error_code ec;
        std::optional<std::filesystem::path> root;
        if (dir != nullptr) {
            if (std::filesystem::exists(*dir / "keel.toml", ec)) {
                root = *dir;
            }
        } else {
            std::filesystem::path at = o.dir.empty() ? std::filesystem::current_path(ec)
                                                     : std::filesystem::absolute(o.dir, ec);
            while (!ec && !at.empty()) {
                if (std::filesystem::exists(at / "keel.toml", ec)) {
                    root = at;
                    break;
                }
                if (at == at.parent_path()) {
                    break;
                }
                at = at.parent_path();
            }
        }
        if (!root) {
            const SourceMap sources;
            CollectingSink sink;
            sink.report(Diagnostic(Code::D0003, std::nullopt,
                                   dir != nullptr ? "no keel.toml in `" + shown(*dir, o.dir) + "`"
                                                  : "no keel.toml in this directory or any parent")
                            .with_help("give a .kl file, or create a package with `keel new`"));
            render(sink, sources, o);
            return std::nullopt;
        }
        const std::filesystem::path toml = *root / "keel.toml";
        std::ifstream in(toml, std::ios::binary);
        if (!in) {
            static_cast<void>(fail("cannot read `" + shown(toml, o.dir) + "`"));
            return std::nullopt;
        }
        SourceMap sources;
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        const FileId file = sources.add(shown(toml, o.dir), text);
        CollectingSink sink;
        std::optional<Manifest> manifest = read_manifest(text, file, sink, version());
        if (!manifest) {
            render(sink, sources, o);
            return std::nullopt;
        }
        Package p{*root, *root / "src" / "main.kl", std::move(*manifest)};
        root_ = std::filesystem::absolute(*root, ec).lexically_normal(); // SARIF's SRCROOT
        if (!std::filesystem::exists(p.source, ec)) {
            p.source = *root / "src" / "lib.kl";
            if (!std::filesystem::exists(p.source, ec)) {
                static_cast<void>(
                    fail("package `" + p.manifest.name + "` has no `src/main.kl` or `src/lib.kl`"));
                return std::nullopt;
            }
        }
        return p;
    }

    // keel.toml's settings, where the command line did not set them (keel-build(1)).
    static void apply(const Manifest& m, const std::filesystem::path& root, CheckOptions& c,
                      Target& t) {
        if (!c.target_given) {
            c.target = m.target;
        }
        if (freestanding(c.target) && m.linker_script) { // keel.toml(5): from the package root
            t.linker_script = root / *m.linker_script;
            if (m.boot) {
                t.boot = root / *m.boot;
            }
        }
        if (m.timeout_ms && !c.timeout_given) {
            c.proof.limits.timeout = std::chrono::milliseconds(*m.timeout_ms);
        }
        if (m.jobs && !c.jobs_given) {
            c.proof.jobs = *m.jobs;
        }
        c.solver = m.solver;
        t.name = m.name;
        t.cc = m.cc;
        t.opt = m.opt;
    }

    // ---- keel new <name> [--lib] [--target <t>] (keel-new(1))

    struct NewOptions {
        bool lib = false;              // --lib
        std::string target = "native"; // --target
    };

    // keel-new(1)'s options, or nothing after the refusal (already printed).
    [[nodiscard]] std::optional<NewOptions> new_options(const Invocation& inv) const {
        NewOptions o;
        for (const std::string& option : inv.options) {
            const std::string_view a = option;
            if (a == "--lib") {
                o.lib = true;
                continue;
            }
            if (name_of(a) != "--target") {
                static_cast<void>(fail("unknown option `" + std::string(a) + "` for `keel new`"));
                return std::nullopt;
            }
            const std::string_view t = a.size() > 9 ? a.substr(9) : "";
            std::string refusal;
            if (t.empty()) {
                refusal = "`--target` needs a target, such as `native`";
            } else if (t != "native" && t != "freestanding-x86_64" && t != "freestanding-riscv64") {
                refusal = "unknown target `" + std::string(t) +
                          "`; the targets are native, freestanding-x86_64 and freestanding-riscv64";
            }
            if (!refusal.empty()) {
                static_cast<void>(fail(refusal));
                return std::nullopt;
            }
            o.target = std::string(t);
        }
        return o;
    }

    [[nodiscard]] int new_package(const Invocation& inv) const {
        const std::optional<NewOptions> options = new_options(inv);
        if (!options) {
            return kBadInvocation;
        }
        const bool lib = options->lib;
        if (inv.words.size() != 1) {
            return fail(inv.words.empty() ? "`keel new` needs a package name: `keel new demo`"
                                          : "`keel new` takes one package name");
        }
        const std::string name(inv.words[0]);
        if (!valid_package_name(name)) {
            return fail("`" + name +
                        "` is not a package name: a letter, then letters, digits, `_` and `-`");
        }
        const std::filesystem::path dir = inv.opts.dir / name;
        std::error_code ec;
        if (std::filesystem::exists(dir, ec) || ec) {
            return fail("`" + name + "` already exists; `keel new` only creates new directories");
        }
        std::filesystem::create_directories(dir / "src", ec);
        if (ec) {
            return fail("cannot create `" + name + "`: " + ec.message());
        }
        const std::vector<std::pair<std::filesystem::path, std::string>> files{
            {"keel.toml", new_manifest(name, version(), options->target)},
            {lib ? "src/lib.kl" : "src/main.kl",
             lib ? new_lib(name) : new_main(name, options->target)},
            {"AGENTS.md", new_agents(name)},
            {".gitignore",
             "# Builds and the proof cache (keel-build(1), keel-prove(1)).\n.keel/\n"},
        };
        for (const auto& [file, text] : files) {
            std::ofstream out(dir / file, std::ios::binary);
            out << text;
            if (!out) {
                return fail("cannot write `" + (std::filesystem::path(name) / file).string() + "`");
            }
        }
        if (!inv.opts.quiet && inv.opts.format == Format::Human) {
            *io_.out << "created " << (lib ? "library" : "package") << " `" << name << "` in "
                     << name << "/\n";
        }
        return kSuccess;
    }

    static std::string new_main(const std::string& name, const std::string& target) {
        if (freestanding(target)) { // keel-build(1) TARGETS: no main and nothing to print to
            return "// " + name + ": created by keel new --target " + target +
                   " (keel-new(1)).\n"
                   "// A freestanding program: your boot code calls `kmain` (keel-build(1) "
                   "TARGETS).\n\n"
                   "/// The entry point, exported as the C symbol `kmain`.\n"
                   "@export(\"kmain\")\n"
                   "fn kmain() {\n}\n\n"
                   "/// Called with a panic's message and source position; then the runtime "
                   "halts (keel-layout(7)).\n"
                   "@panic_handler\n"
                   "fn on_panic(msg: str, at: str) {\n}\n";
        }
        return "// " + name + ": created by keel new (keel-new(1)).\nuse std.io\n\nfn main() {\n" +
               "    io.println(\"hello, " + name + "\")\n}\n";
    }
    static std::string new_lib(const std::string& name) {
        return "// " + name +
               ": created by keel new --lib (keel-new(1)). `keel prove` proves its contract.\n\n"
               "/// The larger of `a` and `b`.\n"
               "fn max(a: u32, b: u32) -> u32\n"
               "    ensures result >= a && result >= b\n"
               "    ensures result == a || result == b\n"
               "= if a > b { a } else { b }\n";
    }
    static std::string new_agents(const std::string& name) {
        return agents_md(agents_manual(), name); // keel-agents(7)'s loop and rules (KEEL-105)
    }

    // Runs the check pipeline, then prints what was asked: a dump, the diagnostics, the timings.
    // After `proved N obligations`: the generics no code uses, which were not proved, since a
    // generic is proved for each type it is used at (keel-generics(7), KEEL-027).
    void say_unused_generics(const CompilerContext& ctx) const {
        if (!ctx.hir || ctx.hir->unused_generics.empty()) {
            return;
        }
        const auto& unused = ctx.hir->unused_generics;
        std::string names;
        for (std::size_t i = 0; i < unused.size(); ++i) {
            std::string sep = ", `";
            if (i == 0) {
                sep = "`";
            } else if (i + 1 == unused.size()) {
                sep = " and `";
            }
            names += sep + std::string(ctx.names.str(unused[i])) + "`";
        }
        *io_.out << "not proved: " << names << (unused.size() == 1 ? ", which is" : ", which are")
                 << " generic and used nowhere (a generic is proved for each type it is used "
                    "at)\n";
    }

    // The prove pass, with keel.toml's solver and --cross's; false when --cross is refused.
    [[nodiscard]] bool add_prove(Pipeline& pipeline, const CheckOptions& c,
                                 proof::DiskCache& cache) const {
        proof::Options options = c.proof;
        // keel.toml(5) proof.solver: z3 is the Toolchain's own (a fake one, in tests)
        const NamedSolver solver = solver_for(c.solver, *tools_);
        if (!c.no_cache) {
            options.cache = &cache;
            // keel's own version too: a cache written by one keel is trusted by no other
            options.solver_id = solver.id;
        }
        if (!c.cross.empty()) {
            if (c.cross == c.solver) {
                return complain("`--cross " + c.cross +
                                "` is keel's own solver here: " + "cross-check with the other one");
            }
            const std::optional<NamedSolver> other = tools_->solver_named(c.cross);
            KEEL_ASSERT(other.has_value(), "--cross was checked when it was read");
            options.cross = other.value().make;
        }
        pipeline.add(make_prove_pass(solver.make, options));
        return true;
    }

    int compile(CompilerContext& ctx, const CheckOptions& c, const Options& o,
                const Target& target) const {
        Pipeline pipeline = tools_->check_pipeline();
        // keel-prove(1): proofs are remembered in .keel/cache/proofs, beside .keel/build
        proof::DiskCache cache((target.state / "cache" / "proofs").string());
        if (c.prove && !add_prove(pipeline, c, cache)) {
            return kBadInvocation;
        }
        if (c.build) {
            pipeline.add(make_erase_pass(c.paranoid, c.test));
            pipeline.add(make_codegen_pass(
                target.name, std::string(ctx.sources.path(ctx.file)), c.paranoid,
                c.test ? std::optional(c.filter) : std::nullopt, freestanding(c.target)));
        }
        const PipelineResult result = pipeline.run(ctx, c.stop);
        if (o.time_passes) {
            print_timings(ctx);
        }
        if (result == PipelineResult::InternalError) {
            *io_.err << "keel: internal compiler error: ";
            for (const std::string& p : ctx.internal_errors) {
                *io_.err << p << '\n';
            }
            *io_.err << "This is a bug in keel, not in your program; please report it with the "
                        "input.\n";
            return kInternalError;
        }
        dump(ctx, c.dump);
        render(ctx.diags, ctx.sources, o);
        const bool proved_all = c.command == "prove" && result == PipelineResult::Completed &&
                                c.stop == Stage::Prove && ctx.diags.error_count() == 0;
        if (proved_all && o.format == Format::Human && !o.quiet) {
            *io_.out << "proved " << ctx.proven
                     << (ctx.proven == 1 ? " obligation" : " obligations") << '\n';
            say_unused_generics(ctx);
        }
        if (ctx.report.cross) {
            print_cross(*ctx.report.cross, c);
        }
        if (ctx.obligations) {
            if (!c.smt_out.empty() && !write_smt(ctx, c, o)) {
                return kBadInvocation;
            }
            if (c.timings) {
                print_proof_timings(ctx, c.proof.jobs);
            }
            if (!c.explain.empty() && !explain(ctx, c.explain, o)) {
                return kBadInvocation;
            }
        }
        return ctx.diags.error_count() == 0 ? kSuccess : kSourceErrors;
    }

    // keel-prove(1) CROSS-CHECKING: the summary line, on stderr.
    void print_cross(const proof::CrossCheck& x, const CheckOptions& c) const {
        const std::string first = x.first.empty() ? c.solver : x.first;
        std::string second = x.second;
        std::string version = x.second_version;
        if (second.empty()) { // no obligation needed a solver: name it as the Toolchain does
            const std::optional<NamedSolver> named = tools_->solver_named(c.cross);
            const std::string id = named.has_value() ? named.value().id : c.cross + " ?";
            second = c.cross;
            version = id.substr(id.find(' ') + 1);
        }
        *io_.err << "cross-checked " << x.checked
                 << (x.checked == 1 ? " obligation" : " obligations") << " with " << second << ' '
                 << version << ": " << x.agree << " agree, " << x.undecided_second
                 << " undecided by " << second << ", " << x.undecided_first << " undecided by "
                 << first << '\n';
    }

    // ---- keel prove --explain, --timings, --smt-out (keel-prove(1), KEEL-039)

    // An invocation problem found after compiling (exit 2), as refuse() words them.
    [[nodiscard]] bool complain(const std::string& message) const {
        *io_.err << "keel: " << message << '\n';
        return false;
    }

    [[nodiscard]] static std::string where(const CompilerContext& ctx, Span span) {
        if (!span.file.valid()) {
            return std::string(ctx.sources.path(ctx.file));
        }
        const auto at = ctx.sources.line_col(span.file, span.lo);
        return std::string(ctx.sources.path(span.file)) + ":" + std::to_string(at.line) + ":" +
               std::to_string(at.col);
    }

    static std::string json_string(std::string_view text) {
        std::string out = "\"";
        for (const char ch : text) {
            const auto u = static_cast<unsigned char>(ch);
            if (ch == '"' || ch == '\\') {
                out += '\\';
                out += ch;
            } else if (u < 0x20) {
                static constexpr std::string_view kHex = "0123456789abcdef";
                out += "\\u00";
                out += kHex[u >> 4];
                out += kHex[u & 0xF];
            } else {
                out += ch;
            }
        }
        return out + "\"";
    }

    // One obligation, for --explain: its code, goal (or why it is unsupported) and path.
    struct Explained {
        std::string code;
        std::string goal;
        std::vector<std::string> knowing;
        proof::Status status = proof::Status::Skipped;
    };

    static Explained explained(const CompilerContext& ctx, std::size_t i) {
        const vc::Obligation& ob = ctx.obligations->items[i];
        Explained e;
        e.code = std::string(code_name(proof::code_for(ob.kind)));
        e.status =
            i < ctx.report.outcomes.size() ? ctx.report.outcomes[i].status : proof::Status::Skipped;
        const bool query = ob.kind != vc::Kind::Unsupported && ob.query.goal != nullptr;
        e.goal = query ? logic::to_keel(ob.query.goal) : ob.detail;
        for (std::size_t a = ob.path_from; a < ob.path_to && a < ob.query.assumptions.size(); ++a) {
            e.knowing.push_back(logic::to_keel(ob.query.assumptions[a]));
        }
        return e;
    }

    void explain_json(const CompilerContext& ctx, const std::string& fn, std::size_t k,
                      std::size_t i) const {
        const vc::Obligation& ob = ctx.obligations->items[i];
        const Explained e = explained(ctx, i);
        const bool placed = ob.span.file.valid();
        const auto at = placed ? ctx.sources.line_col(ob.span.file, ob.span.lo)
                               : decltype(ctx.sources.line_col(ob.span.file, 0)){};
        *io_.out << "{\"function\":" << json_string(fn) << ",\"index\":" << k + 1
                 << ",\"code\":" << json_string(e.code) << ",\"line\":" << at.line
                 << ",\"column\":" << at.col
                 << ",\"status\":" << json_string(proof::status_name(e.status))
                 << ",\"goal\":" << json_string(e.goal) << ",\"knowing\":[";
        for (std::size_t j = 0; j < e.knowing.size(); ++j) {
            *io_.out << (j == 0 ? "" : ",") << json_string(e.knowing[j]);
        }
        *io_.out << "]}\n";
    }

    void explain_human(const CompilerContext& ctx, std::size_t k, std::size_t i) const {
        const vc::Obligation& ob = ctx.obligations->items[i];
        const Explained e = explained(ctx, i);
        *io_.out << k + 1 << ". " << e.code << " " << where(ctx, ob.span) << " "
                 << proof::status_name(e.status) << '\n';
        if (ob.kind == vc::Kind::Unsupported) {
            *io_.out << "   why:     " << e.goal << '\n'; // no query: nothing was tried
            return;
        }
        *io_.out << "   goal:    " << e.goal << '\n';
        if (e.knowing.empty()) {
            *io_.out << "   knowing: (nothing beyond the types)\n";
        }
        for (std::size_t j = 0; j < e.knowing.size(); ++j) {
            *io_.out << (j == 0 ? "   knowing: " : "            ") << e.knowing[j] << '\n';
        }
    }

    // --explain f: every obligation of f, in order, with its status, goal and what was known.
    [[nodiscard]] bool explain(const CompilerContext& ctx, const std::string& fn,
                               const Options& o) const {
        if (!ctx.hir) {
            return complain("`--explain`: nothing was proved");
        }
        const auto& fns = ctx.hir->functions;
        const bool known = std::any_of(fns.begin(), fns.end(), [&](const hir::Function& f) {
            return f.name.valid() && ctx.names.str(f.name) == fn;
        });
        if (!known) {
            return complain("`--explain`: no function `" + fn + "` in " +
                            std::string(ctx.sources.path(ctx.file)));
        }
        const auto& items = ctx.obligations->items;
        std::vector<std::size_t> mine;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (items[i].function == fn) {
                mine.push_back(i);
            }
        }
        const bool json = o.format == Format::Json;
        if (!json) {
            *io_.out << "fn " << fn << ": " << mine.size()
                     << (mine.size() == 1 ? " obligation" : " obligations") << '\n';
        }
        for (std::size_t k = 0; k < mine.size(); ++k) {
            json ? explain_json(ctx, fn, k, mine[k]) : explain_human(ctx, k, mine[k]);
        }
        return true;
    }

    // --timings: totals, the cache's share, the 10 slowest solved, on stderr.
    // `jobs` as proof::Options has it: 0 is one worker per hardware thread.
    void print_proof_timings(const CompilerContext& ctx, unsigned jobs) const {
        const auto& items = ctx.obligations->items;
        const auto& outs = ctx.report.outcomes;
        std::chrono::nanoseconds total{};
        std::vector<std::size_t> solved;
        for (std::size_t i = 0; i < outs.size(); ++i) {
            total += outs[i].time;
            if (outs[i].status != proof::Status::Cached &&
                outs[i].status != proof::Status::Unsupported &&
                outs[i].status != proof::Status::Skipped) {
                solved.push_back(i);
            }
        }
        const auto ms = [](std::chrono::nanoseconds t) {
            return std::chrono::duration_cast<std::chrono::milliseconds>(t).count();
        };
        const unsigned workers = jobs == 0 ? ThreadPool::hardware() : jobs;
        *io_.err << "timings: " << items.size()
                 << (items.size() == 1 ? " obligation, " : " obligations, ") << ms(total)
                 << " ms of solving on " << workers << (workers == 1 ? " worker, " : " workers, ")
                 << ctx.report.cached << " from the cache\n";
        std::stable_sort(solved.begin(), solved.end(),
                         [&](std::size_t a, std::size_t b) { return outs[a].time > outs[b].time; });
        for (std::size_t k = 0; k < solved.size() && k < 10; ++k) {
            const vc::Obligation& ob = items[solved[k]];
            *io_.err << "  " << ms(outs[solved[k]].time) << " ms  "
                     << code_name(proof::code_for(ob.kind)) << " " << where(ctx, ob.span) << " in "
                     << ob.function << '\n';
        }
    }

    // --smt-out dir: each obligation with a query as dir/<n>-<function>-<code>.smt2, replayable.
    [[nodiscard]] bool write_smt(const CompilerContext& ctx, const CheckOptions& c,
                                 const Options& o) const {
        const std::filesystem::path dir = o.dir / c.smt_out;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            return complain("`--smt-out`: cannot create `" + dir.string() + "`: " + ec.message());
        }
        const auto& items = ctx.obligations->items;
        const auto timeout = c.proof.limits.timeout.count();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const vc::Obligation& ob = items[i];
            if (ob.kind == vc::Kind::Unsupported || ob.query.goal == nullptr) {
                continue;
            }
            const std::string code(code_name(proof::code_for(ob.kind)));
            std::string num = std::to_string(i + 1);
            num.insert(0, num.size() < 4 ? 4 - num.size() : 0, '0');
            std::string name = num;
            name += "-";
            name += c_safe(ob.function);
            name += "-";
            name += code;
            name += ".smt2";
            const std::filesystem::path file = dir / name;
            std::ofstream out(file, std::ios::binary);
            out << "; keel prove: obligation " << i + 1 << " of " << items.size() << ", " << code
                << " in " << ob.function << " at " << where(ctx, ob.span) << "\n"
                << "; valid (proven) when the solver answers unsat\n"
                << "; keel: "
                << verdict(i < ctx.report.outcomes.size() ? ctx.report.outcomes[i].status
                                                          : proof::Status::Skipped)
                << "\n"
                << "(set-option :timeout " << timeout << ")\n"
                << logic::to_smtlib(ob.query);
            if (!out) {
                return complain("`--smt-out`: cannot write `" + file.string() + "`");
            }
        }
        return true;
    }

    // What keel concluded, as an SMT solver would answer the file: unsat (proven), sat (a
    // counterexample), unknown (gave up), or not tried.
    static std::string_view verdict(proof::Status s) {
        switch (s) {
        case proof::Status::Proven:
        case proof::Status::Cached:
            return "unsat (proven)";
        case proof::Status::Failed:
            return "sat (a counterexample)";
        case proof::Status::Unknown:
            return "unknown (V0011)";
        case proof::Status::Unsupported:
        case proof::Status::Skipped:
            break;
        }
        return "not tried";
    }

    // A function name as part of a file name: letters, digits and `_`; anything else `_`.
    static std::string c_safe(std::string_view name) {
        std::string out(name.empty() ? "anon" : name);
        for (char& ch : out) {
            const auto u = static_cast<unsigned char>(ch);
            if (std::isalnum(u) == 0 && ch != '_') {
                ch = '_';
            }
        }
        return out;
    }

    void dump(const CompilerContext& ctx, Dump what) const {
        if (what == Dump::Tokens) {
            const auto breaks = lex::statement_breaks(ctx.tokens);
            for (std::size_t i = 0; i < ctx.tokens.size(); ++i) {
                *io_.out << lex::dump(ctx.tokens[i], breaks[i], ctx.sources, ctx.names) << '\n';
            }
        } else if (what == Dump::Ast && !ctx.units.empty() && ctx.units.front().module != nullptr) {
            // the file given (or the package's root), not the modules it uses (KEEL-025, KEEL-090)
            *io_.out << ast::dump(*ctx.units.front().module, ctx.sources, ctx.names);
        } else if (what == Dump::Hir && ctx.hir) {
            *io_.out << hir::dump(*ctx.hir, ctx.names);
        } else if (what == Dump::Exec && ctx.hir) {
            *io_.out << hir::dump(erase::erase(*ctx.hir), ctx.names);
        } else if (what == Dump::Kir && ctx.hir) {
            const own::Program kir = own::lower(*ctx.hir);
            for (const std::string& p : own::validate(kir, *ctx.hir)) {
                *io_.err << "keel: internal compiler error: malformed KIR: " << p << '\n';
            }
            *io_.out << own::dump(kir, *ctx.hir, ctx.names);
        }
    }

    // After a clean build pipeline: write the C, compile it, and for `keel run` run it.
    [[nodiscard]] int link(const CompilerContext& ctx, const CheckOptions& c, const Invocation& inv,
                           const Target& target) const {
        if (!ctx.has_main && !c.emit_c && !freestanding(c.target)) {
            CollectingSink sink;
            sink.report(Diagnostic(Code::C0002, std::nullopt,
                                   "`" + std::string(ctx.sources.path(ctx.file)) +
                                       "` has no `fn main()` to build")
                            .with_help("add `fn main() { ... }`, or use `keel prove` or "
                                       "`keel build --emit c`"));
            render(sink, ctx.sources, inv.opts);
            return kSourceErrors;
        }
        BuildRequest request;
        request.build_dir = target.state / "build";
        request.name = target.name;
        request.cc = target.cc;
        request.opt = target.opt;
        request.target = c.target;
        request.linker_script = target.linker_script;
        request.boot = target.boot;
        request.c_source = ctx.c_source;
        request.release = c.release;
        request.emit_c_only = c.emit_c;
        if (!c.output.empty()) {
            request.output = inv.opts.dir / c.output;
        }
        const BuildResult built = build_program(request);
        if (!built.error.empty()) {
            return fail(built.error);
        }
        if (!built.ok) {
            CollectingSink sink;
            sink.report(
                Diagnostic(Code::C0001, std::nullopt,
                           "the C compiler failed on the generated C: this is a bug in keel")
                    .with_note("command: " + built.cc_command)
                    .with_note("exit status " + std::to_string(built.cc_status) + ": " +
                               first_lines(built.cc_output, 20))
                    .with_help("please report it with the .kl file and this output"));
            render(sink, ctx.sources, inv.opts);
            return static_cast<int>(ExitCode::CcFailed);
        }
        if (!c.run) {
            if (inv.opts.format == Format::Human && !inv.opts.quiet && !c.emit_c) {
                *io_.out << "built "
                         << (target.package ? shown(built.binary, inv.opts.dir)
                                            : built.binary.string())
                         << '\n';
            }
            return kSuccess;
        }
        const std::vector<std::string_view> args(
            inv.words.begin() + static_cast<std::ptrdiff_t>(target.first_arg), inv.words.end());
        return run_program(built.binary, args, *io_.out);
    }

    static std::string first_lines(const std::string& text, std::size_t n) {
        std::string out;
        std::size_t lines = 0;
        for (const char ch : text) {
            if (ch == '\n' && ++lines == n) {
                return out + " ...";
            }
            out += ch == '\n' ? ' ' : ch;
        }
        return out;
    }

    void print_timings(const CompilerContext& ctx) const {
        for (const PassTiming& t : ctx.timings) {
            const double ms = std::chrono::duration<double, std::milli>(t.took).count();
            std::array<char, 32> text{};
            const auto end = std::to_chars(text.data(), text.data() + text.size(), ms,
                                           std::chars_format::fixed, 3);
            *io_.err << "time: " << t.pass << ' ' << std::string_view(text.data(), end.ptr)
                     << " ms\n";
        }
    }

    void render(const CollectingSink& sink, const SourceMap& sources, const Options& o) const {
        std::vector<Diagnostic> diagnostics = sink.sorted();
        if (o.format == Format::Sarif) {
            if (sarif_) { // keel fmt: one log for every file
                sarif_->add(diagnostics, sources);
                return;
            }
            SarifLog log(sarif_options(o));
            log.add(diagnostics, sources);
            *io_.out << log.text();
            return;
        }
        if (o.format == Format::Json) {
            if (json_) { // keel fmt: one header and summary for every file (BUG-0055)
                json_->add(diagnostics, sources);
                return;
            }
            *io_.out << JsonRenderer(std::string(version())).render(diagnostics, sources);
            return;
        }
        if (o.quiet) {
            std::erase_if(diagnostics,
                          [](const Diagnostic& d) { return d.severity != Severity::Error; });
        }
        const bool colour = o.color == Color::Always ||
                            (o.color == Color::Auto && io_.out_is_terminal && !io_.no_color);
        *io_.out << HumanRenderer({.color = colour}).render(diagnostics, sources);
    }

    Io io_;
    const Toolchain* tools_;
    std::filesystem::path root_; // the package's root, once find_package has found it
    // keel fmt --diag=sarif: the log every file adds to; render() is const, so mutable
    mutable std::optional<SarifLog> sarif_;
    mutable std::optional<JsonLog> json_; // keel fmt --diag=json, likewise (BUG-0055)
};

} // namespace

std::span<const Command> commands() noexcept {
    return kCommands;
}

std::string_view version() noexcept {
    return KEEL_VERSION;
}

int run(std::span<const std::string_view> args, Io io, const Toolchain& tools) {
    return Driver(io, tools).run(args);
}

} // namespace keel::driver
