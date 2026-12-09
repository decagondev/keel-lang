// Unit tests for keel explain's reading of keel-errors(7) (KEEL-103), on crafted text: what the
// real manual happens not to contain (links in a body, an entry at the end) is tested here.
#include "errors_manual.h"

#include <doctest/doctest.h>

#include <string>

TEST_CASE("error_entry: plain text, up to the next heading, links as their text") {
    const std::string manual = "# keel-errors(7)\n\n## SECTION\n\n### X0001: first thing\n\n"
                               "**Meaning:** see [keel-types(7)](keel-types.7.md) and **this**.\n\n"
                               "```text\nan **example** line\n```\n\n### X0002: second\n\nNext.\n";
    const auto e = keel::driver::error_entry(manual, "X0001");
    REQUIRE(e.has_value());
    CHECK(e->code == "X0001");
    CHECK(e->title == "first thing");
    CHECK(e->text == "Meaning: see keel-types(7) and this.\n\n    an **example** line\n");
    const auto last = keel::driver::error_entry(manual, "X0002");
    REQUIRE(last.has_value());
    CHECK(last->text == "Next.\n"); // the last entry runs to the end
    CHECK(!keel::driver::error_entry(manual, "X0003"));
    CHECK(!keel::driver::error_entry(manual, "X000")); // a prefix is not a code
}

TEST_CASE("error_entry: the embedded manual is the one in the source tree") {
    CHECK(keel::driver::errors_manual().find("### V0003: arithmetic overflow possible") !=
          std::string::npos);
    CHECK(keel::driver::errors_manual().starts_with("---\ntitle: keel-errors(7)"));
}
