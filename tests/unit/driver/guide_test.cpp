// keel guide and the AGENTS.md of keel new, from keel-agents(7) (KEEL-105).
#include "guide.h"

#include "keel/driver.h"

#include <doctest/doctest.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

const char* const kPage = "---\ntitle: x\n---\n\n# keel-agents(7)\n\n## THE LOOP\n\n```text\n"
                          "1. a\n## not a heading in a block\n```\n\nafter\n\n## RULES\n\n- one\n"
                          "- two\n\n<!-- test: check W4 -->\n```keel\nfn main() {}\n```\n\n"
                          "## SEE ALSO\n\nx\n";

std::string run(const std::vector<std::string_view>& args) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = keel::driver::run(args, {.in = nullptr, .out = &out, .err = &err});
    return std::to_string(code) + "|" + out.str() + "|" + err.str();
}

} // namespace

TEST_CASE("guide_text: from the title on, without front matter or test tags") {
    const std::string t = keel::driver::guide_text(kPage);
    CHECK(t.starts_with("# keel-agents(7)\n"));
    CHECK(t.find("title: x") == std::string::npos);
    CHECK(t.find("<!-- test:") == std::string::npos);
    CHECK(t.find("```keel\nfn main() {}\n```") != std::string::npos);
    CHECK(t.ends_with("x\n"));
}

TEST_CASE("guide_section: a section's body, a `## ` in a code block no end of it") {
    CHECK(keel::driver::guide_section(kPage, "THE LOOP") ==
          "```text\n1. a\n## not a heading in a block\n```\n\nafter\n");
    CHECK(keel::driver::guide_section(kPage, "RULES").starts_with("- one\n- two\n"));
    CHECK(keel::driver::guide_section(kPage, "NOPE").empty());
}

TEST_CASE("agents_md: the package's name, a pointer to keel guide, the loop and the rules") {
    const std::string md = keel::driver::agents_md(kPage, "demo");
    CHECK(md.starts_with("# AGENTS.md: rules for AI agents working on `demo`\n"));
    CHECK(md.find("Run `keel guide`") != std::string::npos);
    CHECK(md.find("## The loop\n\n```text\n1. a\n") != std::string::npos);
    CHECK(md.find("## Rules\n\n- one\n- two\n") != std::string::npos);
}

TEST_CASE("keel guide prints keel-agents(7) as built, and takes no arguments") {
    std::ifstream in(std::string(KEEL_SOURCE_DIR) + "/manual/keel-agents.7.md");
    const std::string page{std::istreambuf_iterator<char>(in), {}};
    CHECK(keel::driver::agents_manual() == page); // embedded at configure time
    CHECK(run({"guide"}) == "0|" + keel::driver::guide_text(page) + "|");
    CHECK(run({"guide", "x"}) == "2||keel: `keel guide` takes no arguments: it prints "
                                 "keel-agents(7)\n");
    CHECK(run({"guide", "--diag=sarif"}).starts_with("2||"));
    for (const char* section : {"THE LOOP", "RULES", "COMMANDS", "FIXING A V CODE"}) {
        CHECK_MESSAGE(!keel::driver::guide_section(page, section).empty(), section);
    }
}
