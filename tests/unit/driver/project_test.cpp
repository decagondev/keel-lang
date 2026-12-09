// keel lsp's projects (keel-lsp(1) What it compiles, KEEL-102): which project a file belongs to,
// and loading it with the editor's texts in place of the disk's.
#include "keel/driver.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>

namespace fs = std::filesystem;

namespace {

// A fresh directory, removed at the end of the test.
class TempDir {
  public:
    TempDir() {
        std::string tmpl = (fs::temp_directory_path() / "keel-project-XXXXXX").string();
        dir_ = fs::path(mkdtemp(tmpl.data()));
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }
    [[nodiscard]] const fs::path& path() const { return dir_; }
    void write(const std::string& rel, const std::string& text) const {
        fs::create_directories((dir_ / rel).parent_path());
        std::ofstream(dir_ / rel) << text;
    }

  private:
    fs::path dir_;
};

constexpr const char* kToml = "[package]\nname = \"p\"\nversion = \"0.1.0\"\n";

} // namespace

TEST_CASE("find_project: a file under a package's src/ is that package") {
    const TempDir t;
    t.write("keel.toml", std::string(kToml) + "[proof]\ntimeout_ms = 1234\njobs = 3\n");
    t.write("src/main.kl", "fn main() {}\n");
    t.write("src/net/ip.kl", "pub fn f() {}\n");
    const auto found = keel::driver::find_project(t.path() / "src" / "net" / "ip.kl");
    const auto* p = std::get_if<keel::driver::Project>(&found);
    REQUIRE(p != nullptr);
    CHECK(p->package);
    CHECK(p->root == t.path());
    CHECK(p->source == t.path() / "src" / "main.kl");
    CHECK(p->proof.limits.timeout == std::chrono::milliseconds(1234));
    CHECK(p->proof.jobs == 3);
    CHECK(p->solver == "z3");
}

TEST_CASE("find_project: keel.toml's proof.solver, cvc5 only in a keel built with it (KEEL-043)") {
    const TempDir t;
    t.write("keel.toml", std::string(kToml) + "[proof]\nsolver = \"cvc5\"\n");
    t.write("src/main.kl", "fn main() {}\n");
    const auto found = keel::driver::find_project(t.path() / "src" / "main.kl");
    if (keel::smt::cvc5_version().empty()) {
        const auto* d = std::get_if<keel::Diagnostic>(&found);
        REQUIRE(d != nullptr);
        CHECK(d->code == keel::Code::D0001);
        CHECK(d->message.ends_with("keel.toml:5:10: this keel is built without cvc5"));
        return;
    }
    const auto* p = std::get_if<keel::driver::Project>(&found);
    REQUIRE(p != nullptr);
    CHECK(p->solver == "cvc5");
    const keel::driver::Toolchain tools;
    CHECK(keel::driver::solver_for("cvc5", tools).id ==
          "keel " + std::string(keel::driver::version()) + ", cvc5 " + keel::smt::cvc5_version());
    CHECK(keel::driver::solver_for("z3", tools).id == keel::driver::cache_solver_id(tools));
}

TEST_CASE("find_project: a library's root is src/lib.kl") {
    const TempDir t;
    t.write("keel.toml", kToml);
    t.write("src/lib.kl", "pub fn f() {}\n");
    const auto found = keel::driver::find_project(t.path() / "src" / "lib.kl");
    REQUIRE(std::holds_alternative<keel::driver::Project>(found));
    CHECK(std::get<keel::driver::Project>(found).source == t.path() / "src" / "lib.kl");
}

TEST_CASE("find_project: a file outside src/, or with no keel.toml above it, is alone") {
    const TempDir t;
    t.write("keel.toml", kToml);
    t.write("src/main.kl", "fn main() {}\n");
    t.write("tools/x.kl", "fn main() {}\n");
    for (const fs::path& f : {t.path() / "tools" / "x.kl", t.path() / "x.kl"}) {
        const auto found = keel::driver::find_project(f);
        const auto* p = std::get_if<keel::driver::Project>(&found);
        REQUIRE(p != nullptr);
        CHECK(!p->package);
        CHECK(p->source == f);
    }
    const TempDir lone;
    const auto found = keel::driver::find_project(lone.path() / "a.kl");
    REQUIRE(std::holds_alternative<keel::driver::Project>(found));
    CHECK(!std::get<keel::driver::Project>(found).package);
}

TEST_CASE("find_project: a bad keel.toml, or no root module, is a D diagnostic naming the place") {
    const TempDir t;
    t.write("keel.toml", "[package]\nnam = 1\n");
    t.write("src/main.kl", "fn main() {}\n");
    const auto bad = keel::driver::find_project(t.path() / "src" / "main.kl");
    const auto* d = std::get_if<keel::Diagnostic>(&bad);
    REQUIRE(d != nullptr);
    CHECK(keel::code_name(d->code).starts_with("D"));
    CHECK(!d->primary.has_value());
    CHECK(d->message.find("keel.toml:") != std::string::npos);
    const TempDir empty;
    empty.write("keel.toml", kToml);
    empty.write("src/other.kl", "fn f() {}\n");
    const auto none = keel::driver::find_project(empty.path() / "src" / "other.kl");
    REQUIRE(std::holds_alternative<keel::Diagnostic>(none));
    CHECK(std::get<keel::Diagnostic>(none).message.find("no `src/main.kl`") != std::string::npos);
}

TEST_CASE("load_project: every module, the root first, an open file's text in place of disk's") {
    const TempDir t;
    t.write("keel.toml", kToml);
    t.write("src/main.kl", "fn main() {}\n");
    t.write("src/b.kl", "pub fn b() {}\n");
    t.write("src/a/c.kl", "pub fn c() {}\n");
    const auto found = keel::driver::find_project(t.path() / "src" / "main.kl");
    const auto& p = std::get<keel::driver::Project>(found);
    const std::string held = "pub fn b2() {}\n";
    const std::string b = (t.path() / "src" / "b.kl").string();
    const keel::driver::OpenText open = [&](const fs::path& f) -> const std::string* {
        return f.string() == b ? &held : nullptr;
    };
    keel::driver::CompilerContext ctx;
    std::string why;
    REQUIRE(keel::driver::load_project(p, open, ctx, why));
    REQUIRE(ctx.units.size() == 3);
    CHECK(ctx.units[0].name.empty());
    CHECK(ctx.units[1].name == "a.c");
    CHECK(ctx.units[2].name == "b");
    CHECK(ctx.file == ctx.units[0].file);
    CHECK(ctx.sources.path(ctx.units[0].file) == (t.path() / "src" / "main.kl").string());
    CHECK(ctx.sources.text(ctx.units[2].file) == held);
    CHECK(ctx.sources.text(ctx.units[1].file) == "pub fn c() {}\n");
}

TEST_CASE("load_project: a file that is no module, or cannot be read, says why") {
    const TempDir t;
    t.write("keel.toml", kToml);
    t.write("src/main.kl", "fn main() {}\n");
    t.write("src/9bad.kl", "fn f() {}\n");
    const auto found = keel::driver::find_project(t.path() / "src" / "main.kl");
    keel::driver::CompilerContext ctx;
    std::string why;
    CHECK(!keel::driver::load_project(std::get<keel::driver::Project>(found), nullptr, ctx, why));
    CHECK(why.find("is not a module") != std::string::npos);
    // Not `{.proof = {}}`: GCC's -O2 then sees std::function members as maybe uninitialized.
    keel::driver::Project gone;
    gone.root = t.path() / "x.kl";
    gone.source = gone.root;
    keel::driver::CompilerContext ctx2;
    CHECK(!keel::driver::load_project(gone, nullptr, ctx2, why));
    CHECK(why.find("cannot read") != std::string::npos);
}

TEST_CASE("cache_solver_id: keel's version, then the solver's") {
    keel::driver::Toolchain tools;
    tools.solver_id = [] { return std::string("z3 9.9"); };
    CHECK(keel::driver::cache_solver_id(tools) ==
          "keel " + std::string(keel::driver::version()) + ", z3 9.9");
}

// keel lsp's prove pass (keel-lsp(1), KEEL-093): with own_only, std's own functions make no
// obligations, while instances of std's generic functions at the project's types still do.
TEST_CASE("the prove pass with own_only: std's own functions skipped, its instances kept") {
    const TempDir t;
    t.write("one.kl", "use std.str\n"
                      "use std.str.{StrBuf}\n"
                      "use std.alloc.{SysAlloc}\n"
                      "fn main() {\n"
                      "    var heap = SysAlloc.new()\n"
                      "    var b = StrBuf.new()\n"
                      "    let _ = b.push_str(&mut heap, \"x\")\n"
                      "    let _ = str.char_len(\"x\", 0)\n"
                      "}\n");
    const auto found = keel::driver::find_project(t.path() / "one.kl");
    const auto& p = std::get<keel::driver::Project>(found);
    const auto functions = [&](bool own_only) {
        keel::driver::CompilerContext ctx;
        std::string why;
        REQUIRE(keel::driver::load_project(p, nullptr, ctx, why));
        REQUIRE(keel::driver::front_end_pipeline().run(ctx, keel::driver::Stage::Own) ==
                keel::driver::PipelineResult::Completed);
        keel::proof::Options options;
        options.jobs = 1;
        keel::driver::Pipeline prove;
        prove.add(keel::driver::make_prove_pass(keel::smt::make_z3_solver, options, own_only));
        (void)prove.run(ctx, keel::driver::Stage::Prove);
        std::set<std::string> names;
        for (const keel::vc::Obligation& o : ctx.obligations->items) {
            names.insert(o.function);
        }
        return names;
    };
    const auto all = functions(false);
    const auto own = functions(true);
    CHECK(all.contains("main"));
    CHECK(own.contains("main"));
    CHECK(all.contains("char_len"));
    CHECK(!own.contains("char_len")); // std's own: keel prove proves it
    const auto instance = [](const std::set<std::string>& s) {
        return std::any_of(s.begin(), s.end(), [](const std::string& n) {
            return n.find("push_str") != std::string::npos;
        });
    };
    CHECK(instance(all));
    CHECK(instance(own)); // an instance at SysAlloc: the project's
}
