// Unit tests for keel.toml (keel.toml(5), KEEL-055): every diagnostic of the TOML subset and of the
// keys, at its place, and the values a valid manifest gives.
#include "manifest.h"

#include "keel/diag.h"
#include "keel/smt.h"
#include "keel/support.h"

#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

using keel::driver::Manifest;
using keel::driver::read_manifest;

const std::string kPackage = "[package]\nname = \"demo\"\nversion = \"0.1.0\"\n";

struct Read {
    std::optional<Manifest> manifest;
    std::vector<std::string> diags; // "D0001 3:5 message | help"
};

Read read(const std::string& text, std::string_view keel_version = "0.4.2") {
    keel::SourceMap sources;
    const keel::FileId file = sources.add("keel.toml", text);
    keel::CollectingSink sink;
    Read r;
    r.manifest = read_manifest(text, file, sink, keel_version);
    for (const keel::Diagnostic& d : sink.reported()) {
        std::string line(keel::code_name(d.code));
        if (d.primary) {
            const keel::LineCol at = sources.line_col(file, d.primary->lo);
            line += " " + std::to_string(at.line) + ":" + std::to_string(at.col);
        }
        line += " " + d.message;
        if (d.help) {
            line += " | " + *d.help;
        }
        r.diags.push_back(line);
    }
    return r;
}

// The one diagnostic `text` (after a valid [package]) gives.
std::string one(const std::string& text) {
    const Read r = read(kPackage + text);
    CHECK(!r.manifest);
    REQUIRE(r.diags.size() == 1);
    return r.diags[0];
}

} // namespace

TEST_CASE("a valid keel.toml gives its values, and the defaults of keel.toml(5) KEYS") {
    const Read minimal = read(kPackage);
    REQUIRE(minimal.manifest);
    CHECK(minimal.diags.empty());
    CHECK(minimal.manifest->name == "demo");
    CHECK(minimal.manifest->version == "0.1.0");
    CHECK(minimal.manifest->target == "native");
    CHECK(!minimal.manifest->cc);
    CHECK(!minimal.manifest->opt);
    CHECK(!minimal.manifest->timeout_ms);
    CHECK(!minimal.manifest->jobs);

    const Read full = read("# a comment\n[package]  # after a header\nname = \"ring-buf_2\"\n"
                           "version = \"1.20.3-rc.1\"\nkeel = \"0.4\"\n\n[build]\n"
                           "target = \"native\"\ncc = \"clang -fsanitize=undefined\"\nopt = 3\n"
                           "[proof]\nsolver = \"z3\"\ntimeout_ms = 1_500\njobs = 0\n"
                           "[deps]\nstd = { builtin = true }\n");
    REQUIRE(full.manifest);
    CHECK(full.manifest->name == "ring-buf_2");
    CHECK(full.manifest->version == "1.20.3-rc.1");
    CHECK(*full.manifest->cc == "clang -fsanitize=undefined");
    CHECK(*full.manifest->opt == 3);
    CHECK(*full.manifest->timeout_ms == 1500);
    CHECK(*full.manifest->jobs == 0);

    // Strings: escapes, including \u; CRLF line ends; blank lines with blanks.
    const Read s = read("[package]\r\nname = \"x\"\r\n   \r\nversion = \"0.1.0\"\r\n[build]\r\n"
                        "cc = \"a\\\"b\\\\c\\td\\u00e9\\u20ac\\ne\"\r\n");
    REQUIRE(s.manifest);
    CHECK(*s.manifest->cc == "a\"b\\c\td\xC3\xA9\xE2\x82\xAC\ne");
}

TEST_CASE("D0001: what is outside the TOML subset is reported where it starts") {
    CHECK(one("[[bin]]\n") ==
          "D0001 4:1 array tables `[[...]]` are not read (keel.toml(5) SYNTAX)");
    CHECK(one("[build.x]\n") == "D0001 4:1 dotted table names are not read (keel.toml(5) SYNTAX)");
    CHECK(one("[build\n") == "D0001 4:1 expected a table header: `[name]`");
    CHECK(one("[build] x\n") == "D0001 4:9 expected the end of the line after the table header | "
                                "one `key = value` per line (keel.toml(5) SYNTAX)");
    CHECK(one("\"opt\" = 1\n") == "D0001 4:1 quoted keys are not read (keel.toml(5) SYNTAX)");
    CHECK(one("= 1\n") == "D0001 4:1 expected a key | a key is letters, digits, `_` and `-`");
    CHECK(
        one("build.opt = 1\n") ==
        "D0001 4:1 dotted keys are not read (keel.toml(5) SYNTAX) | write the key under its table");
    CHECK(one("[build]\nopt 1\n") == "D0001 5:5 expected `=` after `opt`");
    CHECK(one("[build]\nopt =\n") == "D0001 5:6 expected a value after `=`");
    CHECK(one("[build]\ncc = clang\n") ==
          "D0001 5:6 expected a value: a string, an integer, `true`, `false` or `{ ... }` | a "
          "string needs quotes: \"clang\"");
    CHECK(one("[build]\ncc = \"\"\"x\"\"\"\n") ==
          "D0001 5:6 multi-line strings are not read (keel.toml(5) SYNTAX)");
    CHECK(one("[build]\ncc = 'cc'\n") ==
          "D0001 5:6 literal strings ('...') are not read: use \"...\"");
    CHECK(one("[build]\ncc = [\"cc\"]\n") == "D0001 5:6 arrays are not read (keel.toml(5) SYNTAX)");
    CHECK(one("[build]\ncc = \"cc\n") ==
          "D0001 5:6 unterminated string | a string ends on its own line with `\"`");
    CHECK(one("[build]\ncc = \"a\\qb\"\n") ==
          "D0001 5:8 unknown escape; the escapes are \\\" \\\\ \\n \\t \\uXXXX");
    CHECK(one("[build]\ncc = \"\\u12\"\n") == "D0001 5:7 `\\u` needs four hex digits");
    CHECK(one("[build]\ncc = \"\\uD800\"\n") == "D0001 5:7 `\\u` cannot name a surrogate");
    CHECK(one("[build]\ncc = \"a\x01\"\n") ==
          "D0001 5:8 a control character in a string: use an escape");
    CHECK(one("[build]\nopt = 1.5\n") ==
          "D0001 5:7 floats and dates are not read: an integer is digits only");
    CHECK(one("[build]\nopt = 1__2\n") == "D0001 5:7 `1__2` is not an integer");
    CHECK(one("[build]\nopt = _1\n") ==
          "D0001 5:7 expected a value: a string, an integer, `true`, `false` or `{ ... }` | a "
          "string needs quotes: \"_1\"");
    CHECK(one("[build]\nopt = 02\n") == "D0001 5:7 an integer has no leading zero");
    CHECK(one("[build]\nopt = 99999999999999999999\n") ==
          "D0001 5:7 `99999999999999999999` is too large");
    CHECK(one("[build]\nopt = 1 2\n") == "D0001 5:9 expected the end of the line after the value | "
                                         "one `key = value` per line (keel.toml(5) SYNTAX)");
    CHECK(one("[deps]\nstd = { builtin = true\n") ==
          "D0001 5:23 unterminated inline table: it ends with `}` on its own line");
    CHECK(one("[deps]\nstd = { builtin = true; }\n") ==
          "D0001 5:23 expected `,` or `}` in the inline table");
    CHECK(one("[deps]\nstd = { builtin = { on = true } }\n") ==
          "D0001 5:19 nested inline tables are not read (keel.toml(5) SYNTAX)");
    CHECK(one("[deps]\nstd = { builtin = true, builtin = true }\n") ==
          "D0001 5:25 `builtin` is given twice | keep one");
}

TEST_CASE("D0001: tables and keys appear once, and keys belong to a table") {
    const Read before = read("name = \"x\"\n" + kPackage);
    REQUIRE(before.diags.size() == 1);
    CHECK(before.diags[0] ==
          "D0001 1:1 `name` comes before any table: put it under one, such as [package]");
    CHECK(one("[package]\n") ==
          "D0001 4:1 table [package] appears twice | keep one [package] table");
    const Read twice = read("[package]\nname = \"a\"\nname = \"b\"\nversion = \"0.1.0\"\n");
    REQUIRE(twice.diags.size() == 1);
    CHECK(twice.diags[0] == "D0001 3:1 `name` is given twice | keep one");
}

TEST_CASE("D0001: missing or invalid package keys, and keel's version") {
    const Read none = read("[build]\nopt = 1\n");
    REQUIRE(none.diags.size() == 1);
    CHECK(none.diags[0] ==
          "D0001 1:1 keel.toml has no [package] | start it with [package], `name = "
          "\"...\"` and `version = \"0.1.0\"` (keel.toml(5))");
    const Read empty = read("[package]\n");
    REQUIRE(empty.diags.size() == 2);
    CHECK(empty.diags[0] == "D0001 1:1 [package] has no `name` | add `name = \"...\"`");
    CHECK(empty.diags[1] == "D0001 1:1 [package] has no `version` | add `version = \"0.1.0\"`");
    const Read bad = read("[package]\nname = \"9lives\"\nversion = \"1.02.3\"\nkeel = \"0\"\n");
    REQUIRE(bad.diags.size() == 3);
    CHECK(bad.diags[0] == "D0001 2:8 `9lives` is not a package name | a letter, then letters, "
                          "digits, `_` and `-`");
    CHECK(bad.diags[1] ==
          "D0001 3:11 `1.02.3` is not a version | MAJOR.MINOR.PATCH, such as \"0.1.0\"");
    CHECK(bad.diags[2] == "D0001 4:8 `0` is not a keel version | MAJOR.MINOR, such as \"0.3\"");
    const Read newer = read(kPackage + "keel = \"0.5\"\n", "0.4.2");
    REQUIRE(newer.diags.size() == 1);
    CHECK(newer.diags[0] ==
          "D0001 4:8 this package needs keel 0.5 or newer; this is keel 0.4.2 | use a newer keel");
    CHECK(read(kPackage + "keel = \"0.4\"\n", "0.4.2").manifest);
    CHECK(read(kPackage + "keel = \"0.3\"\n", "1.0.0").manifest);
    CHECK(read(kPackage + "keel = \"9.9\"\n", "0.4.2-dev").diags.size() == 1);
    const Read typed = read("[package]\nname = 1\nversion = true\n");
    REQUIRE(typed.diags.size() == 2);
    CHECK(typed.diags[0] == "D0001 2:8 `name` must be a string, not an integer");
    CHECK(typed.diags[1] == "D0001 3:11 `version` must be a string, not a boolean");
}

TEST_CASE("D0001: build, proof and deps values") {
    CHECK(one("[build]\ntarget = \"natve\"\n") ==
          "D0001 5:10 unknown target `natve` | did you mean `native`?");
    CHECK(one("[build]\ntarget = \"wasm\"\n") ==
          "D0001 5:10 unknown target `wasm` | the targets are native, freestanding-x86_64 and "
          "freestanding-riscv64");
    CHECK(one("[build]\ncc = \"  \"\n") ==
          "D0001 5:6 `cc` is empty | name a C compiler, or leave `cc` out");
    CHECK(one("[build]\nopt = 4\n") == "D0001 5:7 `opt` is 4: it must be 0, 1, 2 or 3");
    CHECK(one("[build]\nopt = -1\n") == "D0001 5:7 `opt` is -1: it must be 0, 1, 2 or 3");
    CHECK(one("[build]\nopt = \"2\"\n") == "D0001 5:7 `opt` must be an integer, not a string");
    CHECK(one("[build]\nboot = \"boot.S\"\n") ==
          "D0001 5:1 `boot` is for freestanding targets only "
          "| leave it out for `target = \"native\"`");
    CHECK(one("[build]\nlinker_script = \"l.ld\"\n") ==
          "D0001 5:1 `linker_script` is for freestanding targets only | leave it out for `target "
          "= \"native\"`");
    // keel-build(1) TARGETS (KEEL-084): a boot file is linked into an ELF, which needs a script.
    CHECK(one("[build]\ntarget = \"freestanding-riscv64\"\nboot = \"boot.S\"\n") ==
          "D0001 6:1 `boot` needs a `linker_script` | boot code is linked into an ELF, which "
          "takes a linker script; without one the build is an object file");
    CHECK(one("[build]\nboot = \"b.S\"\ntarget = \"freestanding-x86_64\"\n") ==
          "D0001 5:1 `boot` needs a `linker_script` | boot code is linked into an ELF, which "
          "takes a linker script; without one the build is an object file");
    if (keel::smt::cvc5_version().empty()) { // KEEL-043: cvc5 is optional
        CHECK(one("[proof]\nsolver = \"cvc5\"\n") ==
              "D0001 5:10 this keel is built without cvc5 | use `solver = \"z3\"`, or a keel built "
              "with cvc5 (`keel --version` names it)");
    } else {
        const Read r = read(kPackage + "[proof]\nsolver = \"cvc5\"\n");
        REQUIRE(r.manifest);
        CHECK(r.manifest->solver == "cvc5");
    }
    CHECK(one("[proof]\nsolver = \"yices\"\n") ==
          "D0001 5:10 unknown solver `yices` | the solvers are z3 and cvc5");
    CHECK(one("[proof]\ntimeout_ms = 0\n") ==
          "D0001 5:14 `timeout_ms` is 0: it must be at least 1 (milliseconds)");
    CHECK(one("[proof]\njobs = 1025\n") ==
          "D0001 5:8 `jobs` is 1025: it must be 0 (one per core) to 1024");
    CHECK(one("[deps]\nnet = { path = \"../net\" }\n") ==
          "D0001 5:1 dependency `net`: only `std` can be a dependency yet | packages other than "
          "std wait on the package manager (keel.toml(5), Q-04)");
    CHECK(one("[deps]\nstd = true\n") == "D0001 5:7 `std` must be an inline table, not a boolean");
    CHECK(one("[deps]\nstd = {}\n") ==
          "D0001 5:7 `std` needs `builtin = true` | write `std = { builtin = true }`");
    CHECK(one("[deps]\nstd = { builtin = false }\n") ==
          "D0001 5:19 `std` is built in: `builtin` must be true");
}

TEST_CASE("keel-build(1) TARGETS: a freestanding target, its linker script and boot code") {
    for (const std::string_view t : {"freestanding-x86_64", "freestanding-riscv64"}) {
        const Read r = read(kPackage + "[build]\nboot = \"boot.S\"\nlinker_script = \"k.ld\"\n" +
                            "target = \"" + std::string(t) + "\"\n");
        REQUIRE(r.manifest);
        CHECK(r.manifest->target == t);
        CHECK(r.manifest->linker_script == "k.ld");
        CHECK(r.manifest->boot == "boot.S");
    }
    const Read object = read(kPackage + "[build]\ntarget = \"freestanding-x86_64\"\n");
    REQUIRE(object.manifest);
    CHECK(!object.manifest->linker_script);
    CHECK(!object.manifest->boot);
}

TEST_CASE("D0002: an unknown table or key, with a did-you-mean when one is close") {
    CHECK(one("[biuld]\n") == "D0002 4:1 unknown table [biuld] | did you mean `build`?");
    CHECK(one("[tests]\n") == "D0002 4:1 unknown table [tests] | see keel.toml(5) KEYS");
    CHECK(one("[build]\noptt = 2\n") == "D0002 5:1 unknown key `optt` in [build] | did you mean "
                                        "`opt`?");
    CHECK(one("[proof]\ntimeout = 5\n") ==
          "D0002 5:1 unknown key `timeout` in [proof] | did you mean `timeout_ms`?");
    CHECK(one("[package]\n") != ""); // (a repeated table is D0001, above)
    const Read r = read("[package]\nname = \"x\"\nversion = \"0.1.0\"\nauthors = \"me\"\n");
    REQUIRE(r.diags.size() == 1);
    CHECK(r.diags[0] == "D0002 4:1 unknown key `authors` in [package] | see keel.toml(5) KEYS");
    CHECK(one("[deps]\nstd = { biultin = true }\n") ==
          "D0002 5:9 unknown key `biultin` for `std` | did you mean `builtin`?");
}

TEST_CASE("every mistake is reported in one run, and a keel.toml with any is not read") {
    const Read r = read("[package]\nname = 1\n[build]\nopt = 9\nfoo = 1\n[proof]\njobs = x\n");
    CHECK(!r.manifest);
    CHECK(r.diags.size() == 5); // name's type, no version, opt, foo, jobs' value
}

TEST_CASE("keel new's keel.toml reads back (NEW-001)") {
    for (const std::string_view name : {"demo", "ring-buf", "a_1", "Z"}) {
        const std::string text = keel::driver::new_manifest(name, "0.4.2");
        CHECK(text.find("keel = \"0.4\"") != std::string::npos);
        const Read r = read(text, "0.4.2");
        REQUIRE(r.manifest);
        CHECK(r.manifest->name == name);
        CHECK(r.manifest->version == "0.1.0");
    }
    for (const std::string_view t : {"native", "freestanding-x86_64", "freestanding-riscv64"}) {
        const Read r = read(keel::driver::new_manifest("k", "0.4.2", t), "0.4.2");
        REQUIRE(r.manifest);
        CHECK(r.manifest->target == t);
    }
    CHECK(keel::driver::valid_package_name("a-b_c9"));
    CHECK(!keel::driver::valid_package_name(""));
    CHECK(!keel::driver::valid_package_name("_a"));
    CHECK(!keel::driver::valid_package_name("a.b"));
    CHECK(!keel::driver::valid_package_name("a b"));
}
