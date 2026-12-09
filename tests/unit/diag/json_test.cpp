#include "keel/diag.h"

#include <doctest/doctest.h>
#include <string>

using keel::Code;

namespace {
keel::SourceMap example_file(keel::FileId& f) {
    keel::SourceMap sm;
    f = sm.add("src/main.kl", "fn add(a: u32, b: u32) -> u32 {\n    a + b\n}\n");
    return sm;
}
} // namespace

// The exact example from keel-diagnostics(5): if this test changes, the man page changes too.
TEST_CASE("JsonRenderer: matches the keel-diagnostics(5) example byte for byte") {
    keel::FileId f;
    const keel::SourceMap sm = example_file(f);
    const std::uint32_t lo = *sm.offset(f, {2, 5});
    const keel::Span span{f, lo, lo + 5};
    const keel::Diagnostic d =
        keel::Diagnostic(Code::V0003, span, "arithmetic overflow possible")
            .with_label(span, "u32 addition may exceed u32.MAX")
            .with_help("add a precondition, e.g. `requires a + b <= u32.MAX`")
            .with_counterexample("a", "4294967295")
            .with_counterexample("b", "1");
    const std::string expected =
        R"({"schema":1,"keel":"0.1.0"})"
        "\n"
        R"({"code":"V0003","severity":"error","message":"arithmetic overflow possible","file":"src/main.kl","line":2,"col":5,"end_line":2,"end_col":10,"labels":[{"file":"src/main.kl","line":2,"col":5,"end_line":2,"end_col":10,"text":"u32 addition may exceed u32.MAX"}],"notes":[],"help":"add a precondition, e.g. `requires a + b <= u32.MAX`","counterexample":{"a":"4294967295","b":"1"}})"
        "\n"
        R"({"summary":{"errors":1,"warnings":0,"notes":0}})"
        "\n";
    CHECK(keel::JsonRenderer("0.1.0").render({&d, 1}, sm) == expected);
}

TEST_CASE("JsonRenderer: no location means no location fields") {
    const keel::SourceMap sm;
    const keel::Diagnostic d(Code::D0003, std::nullopt, "no keel.toml found");
    const std::string out = keel::JsonRenderer("x").render({&d, 1}, sm);
    CHECK(
        out.find(
            R"({"code":"D0003","severity":"error","message":"no keel.toml found","labels":[],"notes":[]})") !=
        std::string::npos);
}

TEST_CASE("JsonRenderer: escapes, one-line messages and invalid UTF-8") {
    const keel::SourceMap sm;
    const keel::Diagnostic d = keel::Diagnostic(Code::D0001, std::nullopt,
                                                "a\"b\\c\nd\te\x1b"
                                                "f\xff")
                                   .with_note("line1\nline2");
    const std::string out = keel::JsonRenderer("x").render({&d, 1}, sm);
    // message: newline becomes a space (messages are one line), tab and ESC escaped, bad byte ->
    // U+FFFD
    CHECK(out.find(R"("message":"a\"b\\c d\te\u001bf)"
                   "\xEF\xBF\xBD"
                   R"(")") != std::string::npos);
    CHECK(out.find(R"("notes":["line1\nline2"])") != std::string::npos);
}

TEST_CASE("JsonRenderer: empty input is just header and summary") {
    const keel::SourceMap sm;
    CHECK(
        keel::JsonRenderer("9").render({}, sm) ==
        "{\"schema\":1,\"keel\":\"9\"}\n{\"summary\":{\"errors\":0,\"warnings\":0,\"notes\":0}}\n");
}
