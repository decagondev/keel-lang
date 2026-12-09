#include "keel/support.h"

#include <doctest/doctest.h>
#include <memory>
#include <string>

namespace {
keel::Result<int, std::string> parse_digit(char c) {
    if (c < '0' || c > '9') {
        return keel::err(std::string("not a digit"));
    }
    return c - '0';
}
} // namespace

TEST_CASE("Result: value or error, never both") {
    auto good = parse_digit('7');
    auto bad = parse_digit('x');
    REQUIRE(good.ok());
    CHECK(good.value() == 7);
    REQUIRE(!bad);
    CHECK(bad.error() == "not a digit");
    CHECK(bad.value_or(-1) == -1);
}

TEST_CASE("Result: move-only values and Unit") {
    keel::Result<std::unique_ptr<int>, int> r = std::make_unique<int>(5);
    std::unique_ptr<int> p = std::move(r).value();
    CHECK(*p == 5);
    keel::Result<keel::Unit, int> done = keel::Unit{};
    CHECK(done.ok());
}

TEST_CASE("Result: same type for value and error is unambiguous") {
    keel::Result<int, int> v = 1;
    keel::Result<int, int> e = keel::err(1);
    CHECK(v.ok());
    CHECK(!e.ok());
}
