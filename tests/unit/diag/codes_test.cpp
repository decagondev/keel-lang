#include "keel/diag.h"

#include <doctest/doctest.h>
#include <set>
#include <string>

using keel::Code;
using keel::Severity;

TEST_CASE("codes: name, title and default severity come from one table") {
    CHECK(keel::code_name(Code::V0003) == "V0003");
    CHECK(keel::code_title(Code::V0003) == "arithmetic overflow possible");
    CHECK(keel::default_severity(Code::L0001) == Severity::Error);
    CHECK(keel::default_severity(Code::W0001) == Severity::Warning);
}

TEST_CASE("codes: lookup by name is exact") {
    CHECK(keel::code_from_name("O0006") == Code::O0006);
    CHECK(!keel::code_from_name("V9999").has_value());
    CHECK(!keel::code_from_name("v0003").has_value());
    CHECK(!keel::code_from_name("").has_value());
}

TEST_CASE("codes: every code is listed once and round-trips through its name") {
    std::set<std::string> names;
    for (Code c : keel::all_codes()) {
        CHECK(names.insert(std::string(keel::code_name(c))).second);
        CHECK(keel::code_from_name(keel::code_name(c)) == c);
    }
    CHECK(names.size() == keel::all_codes().size());
}

TEST_CASE("Diagnostic: severity defaults from the code, builders chain") {
    const keel::Span s{keel::FileId{0}, 1, 2};
    auto d = keel::Diagnostic(Code::W0001, s, "unused variable `x`")
                 .with_label(s, "never read")
                 .with_note("declared here")
                 .with_help("remove it or prefix it with `_`")
                 .with_counterexample("x", "1");
    CHECK(d.severity == Severity::Warning);
    CHECK(d.labels.size() == 1);
    CHECK(d.notes.size() == 1);
    CHECK(d.help == "remove it or prefix it with `_`");
    CHECK(d.counterexample.size() == 1);
}
