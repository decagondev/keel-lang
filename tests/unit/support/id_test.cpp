#include "keel/support.h"

#include <doctest/doctest.h>
#include <type_traits>
#include <unordered_set>

namespace {
struct ATag {};
struct BTag {};
using A = keel::Id<ATag>;
using B = keel::Id<BTag>;
} // namespace

// Compile-time guarantees: distinct tags never mix, and the type stays 32 bits.
static_assert(!std::is_convertible_v<A, B> && !std::is_constructible_v<A, B>);
static_assert(!std::is_convertible_v<std::uint32_t, A>, "construction from raw must be explicit");
static_assert(sizeof(A) == 4 && std::is_trivially_copyable_v<A>);

TEST_CASE("Id: default is invalid, explicit raw is valid") {
    constexpr A none;
    constexpr A first{0};
    static_assert(!none.valid() && first.valid());
    CHECK(first.raw() == 0);
}

TEST_CASE("Id: ordered and hashable") {
    CHECK(A{1} < A{2});
    CHECK(A{3} == A{3});
    std::unordered_set<A> set{A{1}, A{1}, A{2}};
    CHECK(set.size() == 2);
}
