// Small human-format checks. Full layouts are covered by golden files (tests/smoke/diag/golden/).
#include "keel/diag.h"

#include <doctest/doctest.h>
#include <string>

using keel::Code;

TEST_CASE("HumanRenderer: nothing to report prints nothing") {
    const keel::SourceMap sm;
    CHECK(keel::HumanRenderer().render({}, sm).empty());
}

TEST_CASE("HumanRenderer: summary pluralizes and omits zero counts") {
    const keel::SourceMap sm;
    const keel::Diagnostic one(Code::D0003, std::nullopt, "no keel.toml found");
    CHECK(keel::HumanRenderer().render({&one, 1}, sm).ends_with("\n1 error\n"));
    std::vector<keel::Diagnostic> ds{keel::Diagnostic(Code::D0001, std::nullopt, "a"),
                                     keel::Diagnostic(Code::D0002, std::nullopt, "b"),
                                     keel::Diagnostic(Code::W0002, std::nullopt, "c")};
    CHECK(keel::HumanRenderer().render(ds, sm).ends_with("\n2 errors, 1 warning\n"));
}

TEST_CASE("HumanRenderer: header and trailer lines for an unlocated diagnostic") {
    const keel::SourceMap sm;
    const keel::Diagnostic d = keel::Diagnostic(Code::D0003, std::nullopt, "no keel.toml found")
                                   .with_help("run `keel new` or pass a file");
    CHECK(keel::HumanRenderer().render({&d, 1}, sm) ==
          "error[D0003]: no keel.toml found\n  = help: run `keel new` or pass a file\n\n1 error\n");
}

TEST_CASE("HumanRenderer: colour only when asked") {
    const keel::SourceMap sm;
    const keel::Diagnostic d(Code::D0003, std::nullopt, "x");
    CHECK(keel::HumanRenderer({.color = false}).render({&d, 1}, sm).find('\x1b') ==
          std::string::npos);
    CHECK(keel::HumanRenderer({.color = true}).render({&d, 1}, sm).find('\x1b') !=
          std::string::npos);
}

TEST_CASE("HumanRenderer: text from sources cannot inject terminal escapes") {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("evil.kl", "let x = \"\x1b]0;pwned\x07\x1b[2J\"\n");
    const keel::Span s{f, 0, 3};
    const keel::Diagnostic d = keel::Diagnostic(Code::W0001, s, "msg \x1b[31m red")
                                   .with_label(s, "label \x1b[1m")
                                   .with_note("note \x07")
                                   .with_help("help \x1b")
                                   .with_counterexample("x", "\x1b[0m");
    const std::string out = keel::HumanRenderer({.color = false}).render({&d, 1}, sm);
    CHECK(out.find('\x1b') == std::string::npos);
    CHECK(out.find('\x07') == std::string::npos);
    CHECK(out.find("\xEF\xBF\xBD]0;pwned") != std::string::npos); // shown, but defused
}
