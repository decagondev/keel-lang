#include "keel/support.h"

#include <doctest/doctest.h>

static_assert(sizeof(keel::Span) == 12, "architecture/01: spans are 12 bytes");

TEST_CASE("Span: len, contains, merge") {
    const keel::FileId f{0};
    const keel::Span a{f, 2, 5};
    const keel::Span b{f, 4, 9};
    CHECK(a.len() == 3);
    CHECK(a.merge(b) == keel::Span{f, 2, 9});
    CHECK(b.merge(a) == keel::Span{f, 2, 9});
    CHECK(a.merge(b).contains(a));
    CHECK(!a.contains(b));
    CHECK(keel::Span{f, 3, 3}.len() == 0);
}
