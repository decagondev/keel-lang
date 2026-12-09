// keel-diagnostics(5) SARIF (KEEL-104): the renderer's mapping, one piece at a time.
#include "keel/diag.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <string>
#include <vector>

using keel::Code;
using keel::Diagnostic;
using nlohmann::json;

namespace {

keel::SarifOptions options() {
    return {.tool_version = "1.2.3",
            .docs_url = "https://docs.example/",
            .root_uri = "file:///home/me/p/",
            .locate = {}};
}

json render(const std::vector<Diagnostic>& ds, const keel::SourceMap& sm,
            keel::SarifOptions o = options()) {
    return json::parse(keel::SarifRenderer(std::move(o)).render(ds, sm));
}

} // namespace

TEST_CASE("sarif: an empty log is one run of keel, with no rules and no results") {
    const keel::SourceMap sm;
    const json log = render({}, sm);
    CHECK(log["version"] == "2.1.0");
    CHECK(log["$schema"].get<std::string>().ends_with("/sarif-schema-2.1.0.json"));
    const json& run = log["runs"][0];
    CHECK(run["tool"]["driver"]["name"] == "keel");
    CHECK(run["tool"]["driver"]["version"] == "1.2.3");
    CHECK(run["tool"]["driver"]["semanticVersion"] == "1.2.3");
    CHECK(run["tool"]["driver"]["informationUri"] == "https://docs.example/");
    CHECK(run["tool"]["driver"]["rules"].empty());
    CHECK(run["results"].empty());
    CHECK(run["columnKind"] == "unicodeCodePoints");
    CHECK(run["originalUriBaseIds"]["SRCROOT"]["uri"] == "file:///home/me/p/");
    CHECK(run["originalUriBaseIds"]["KEELSTD"].contains("description"));
    CHECK(!run["originalUriBaseIds"]["KEELSTD"].contains("uri"));
}

TEST_CASE("sarif: without a root there is no SRCROOT base") {
    const keel::SourceMap sm;
    keel::SarifOptions o = options();
    o.root_uri.clear();
    CHECK(!render({}, sm, o)["runs"][0]["originalUriBaseIds"].contains("SRCROOT"));
}

TEST_CASE("sarif: a rule per code, in order of first use, with its title, link and level") {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("a.kl", "x\n");
    std::vector<Diagnostic> ds;
    ds.emplace_back(Code::W0003, keel::Span{f, 0, 1}, "w");
    ds.emplace_back(Code::V0003, keel::Span{f, 0, 1}, "v");
    ds.emplace_back(Code::W0003, keel::Span{f, 0, 1}, "w again");
    ds.back().severity = keel::Severity::Note; // the result's level, not the rule's default
    const json run = render(ds, sm)["runs"][0];
    const json& rules = run["tool"]["driver"]["rules"];
    REQUIRE(rules.size() == 2);
    CHECK(rules[0]["id"] == "W0003");
    CHECK(rules[0]["shortDescription"]["text"] == keel::code_title(Code::W0003));
    CHECK(rules[0]["defaultConfiguration"]["level"] == "warning");
    CHECK(rules[1]["id"] == "V0003");
    CHECK(rules[1]["helpUri"] == "https://docs.example/manual/keel-errors.7.html#"
                                 "v0003-arithmetic-overflow-possible");
    CHECK(run["results"][0]["ruleIndex"] == 0);
    CHECK(run["results"][1]["ruleIndex"] == 1);
    CHECK(run["results"][2]["ruleIndex"] == 0);
    CHECK(run["results"][2]["level"] == "note");
}

TEST_CASE("sarif: the message has its notes, counterexample and help, in the human order") {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("a.kl", "x\n");
    Diagnostic d(Code::V0003, keel::Span{f, 0, 1}, "overflow\non two lines");
    d.with_note("n1").with_note("n2").with_help("h").with_counterexample("a", "1");
    d.with_counterexample("b", "2");
    const json r = render({d}, sm)["runs"][0]["results"][0];
    CHECK(r["message"]["text"] ==
          "overflow on two lines\nnote: n1\nnote: n2\ncounterexample: a = 1, b = 2\nhelp: h");
    CHECK(r["properties"]["notes"] == json({"n1", "n2"}));
    CHECK(r["properties"]["help"] == "h");
    CHECK(r["properties"]["counterexample"] == json({{"a", "1"}, {"b", "2"}}));
    CHECK(r["properties"]["counterexample"].begin().key() == "a"); // source order
}

TEST_CASE("sarif: no location, no labels: no locations, no relatedLocations, no help property") {
    const keel::SourceMap sm;
    const json r = render({Diagnostic(Code::D0003, std::nullopt, "no keel.toml found")},
                          sm)["runs"][0]["results"][0];
    CHECK(!r.contains("locations"));
    CHECK(!r.contains("relatedLocations"));
    CHECK(r["properties"] == json({{"notes", json::array()}}));
}

TEST_CASE("sarif: regions count characters from 1, endColumn exclusive, across lines") {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("é.kl", "é = 1\nab\n");
    Diagnostic d(Code::T0001, keel::Span{f, 2, 9},
                 "m"); // from the space after é (2 bytes) past `b`
    d.with_label(keel::Span{f, 0, 0}, "empty");
    const json r = render({d}, sm)["runs"][0]["results"][0];
    CHECK(r["locations"][0]["physicalLocation"]["region"] ==
          json({{"startLine", 1}, {"startColumn", 2}, {"endLine", 2}, {"endColumn", 3}}));
    CHECK(r["locations"][0]["physicalLocation"]["artifactLocation"] ==
          json({{"uri", "%C3%A9.kl"}, {"uriBaseId", "SRCROOT"}}));
    const json& l = r["relatedLocations"][0];
    CHECK(l["id"] == 1);
    CHECK(l["message"]["text"] == "empty");
    CHECK(l["physicalLocation"]["region"] ==
          json({{"startLine", 1}, {"startColumn", 1}, {"endLine", 1}, {"endColumn", 1}}));
}

TEST_CASE("sarif: locate decides each artifact: under the root, absolute, or std's") {
    keel::SourceMap sm;
    const keel::FileId mine = sm.add("src/main.kl", "x\n");
    const keel::FileId far = sm.add("/elsewhere/x.kl", "x\n");
    const keel::FileId lib = sm.add("std/vec.kl", "x\n");
    keel::SarifOptions o = options();
    o.locate = [](std::string_view p) -> keel::SarifArtifact {
        if (p.starts_with("/")) {
            return {"file://" + keel::uri_encode(p), ""};
        }
        if (p.starts_with("std/")) {
            return {std::string(p), "KEELSTD"};
        }
        return {keel::uri_encode(p), "SRCROOT"};
    };
    std::vector<Diagnostic> ds;
    for (const keel::FileId f : {mine, far, lib}) {
        ds.emplace_back(Code::T0001, keel::Span{f, 0, 1}, "m");
    }
    const json rs = render(ds, sm, o)["runs"][0]["results"];
    const auto artifact = [&](std::size_t i) {
        return rs[i]["locations"][0]["physicalLocation"]["artifactLocation"];
    };
    CHECK(artifact(0) == json({{"uri", "src/main.kl"}, {"uriBaseId", "SRCROOT"}}));
    CHECK(artifact(1) == json({{"uri", "file:///elsewhere/x.kl"}}));
    CHECK(artifact(2) == json({{"uri", "std/vec.kl"}, {"uriBaseId", "KEELSTD"}}));
}

TEST_CASE("sarif: a log of several batches is the log of them all, rules shared") {
    keel::SourceMap a;
    const keel::FileId fa = a.add("a.kl", "x\n");
    keel::SourceMap b;
    const keel::FileId fb = b.add("b.kl", "y\n");
    keel::SarifLog log(options());
    log.add(std::vector<Diagnostic>{Diagnostic(Code::T0001, keel::Span{fa, 0, 1}, "a")}, a);
    log.add(std::vector<Diagnostic>{Diagnostic(Code::T0001, keel::Span{fb, 0, 1}, "b"),
                                    Diagnostic(Code::P0001, keel::Span{fb, 0, 1}, "c")},
            b);
    const json run = json::parse(log.text())["runs"][0];
    CHECK(run["tool"]["driver"]["rules"].size() == 2);
    REQUIRE(run["results"].size() == 3);
    CHECK(run["results"][1]["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] ==
          "b.kl");
    CHECK(run["results"][1]["ruleIndex"] == 0);
    CHECK(run["results"][2]["ruleIndex"] == 1);
}

TEST_CASE("uri_encode: the unreserved bytes and / stay, the rest is %XX") {
    CHECK(keel::uri_encode("src/net/ip_v4-x.y~z.kl") == "src/net/ip_v4-x.y~z.kl");
    CHECK(keel::uri_encode("a b#c?d%e") == "a%20b%23c%3Fd%25e");
    CHECK(keel::uri_encode("é") == "%C3%A9");
    CHECK(keel::uri_encode("\\") == "%5C");
}

TEST_CASE("errors_anchor: the heading `CODE: title` as the site's Markdown ids it") {
    CHECK(keel::errors_anchor(Code::L0001) == "l0001-unexpected-character");
    CHECK(keel::errors_anchor(Code::V0011) == "v0011-solver-gave-up-unknown-or-timeout");
    CHECK(keel::errors_anchor(Code::N0005) == "n0005-old-outside-postcondition");
    for (const Code c : keel::all_codes()) {
        const std::string a = keel::errors_anchor(c);
        std::string code(keel::code_name(c));
        for (char& ch : code) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        CHECK(a.starts_with(code + "-"));
        CHECK(a.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos);
        CHECK(a.find("--") == std::string::npos);
        CHECK(!a.ends_with("-"));
    }
}
