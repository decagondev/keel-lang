#include "keel/diag.h"

#include <doctest/doctest.h>

using keel::Code;

TEST_CASE("CollectingSink: counts errors as reported") {
    keel::CollectingSink sink;
    const keel::Span s{keel::FileId{0}, 0, 1};
    sink.report(keel::Diagnostic(Code::W0001, s, "w"));
    CHECK(sink.error_count() == 0);
    sink.report(keel::Diagnostic(Code::T0001, s, "e"));
    sink.report(keel::Diagnostic(Code::T0001, s, "e"));
    CHECK(sink.error_count() == 2);
    CHECK(sink.count(keel::Severity::Warning) == 1);
}

TEST_CASE(
    "CollectingSink: sorted puts unlocated first, then file, offset, code; removes duplicates") {
    keel::CollectingSink sink;
    const keel::FileId a{0};
    const keel::FileId b{1};
    sink.report(keel::Diagnostic(Code::T0001, keel::Span{b, 0, 1}, "in b"));
    sink.report(keel::Diagnostic(Code::V0003, keel::Span{a, 9, 10}, "late"));
    sink.report(keel::Diagnostic(Code::N0001, keel::Span{a, 2, 3}, "early"));
    sink.report(keel::Diagnostic(Code::D0003, std::nullopt, "no keel.toml found"));
    sink.report(keel::Diagnostic(Code::L0001, keel::Span{a, 2, 3}, "same place, smaller code"));
    sink.report(keel::Diagnostic(Code::V0003, keel::Span{a, 9, 10}, "late")); // exact duplicate
    const auto out = sink.sorted();
    REQUIRE(out.size() == 5);
    CHECK(out[0].code == Code::D0003);
    CHECK(out[1].code == Code::L0001);
    CHECK(out[2].code == Code::N0001);
    CHECK(out[3].code == Code::V0003);
    CHECK(out[4].code == Code::T0001);
}
