#include "keel/support.h"

#include <cstdint>
#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {
struct Node {
    int kind;
    keel::Span span;
};
} // namespace

// IR types must be trivially destructible: the arena never runs destructors.
static_assert(keel::ArenaAllocatable<Node>);
static_assert(!keel::ArenaAllocatable<std::string>);
static_assert(!keel::ArenaAllocatable<std::vector<int>>);

TEST_CASE("Arena: make constructs in place") {
    keel::Arena arena;
    Node* n = arena.make<Node>(Node{7, {}});
    CHECK(n->kind == 7);
}

TEST_CASE("Arena: make_array is value-initialized") {
    keel::Arena arena;
    auto xs = arena.make_array<std::uint64_t>(100);
    REQUIRE(xs.size() == 100);
    for (auto x : xs) {
        CHECK(x == 0);
    }
}

TEST_CASE("Arena: alignment up to a page, including inside a fresh block") {
    keel::Arena arena{256};
    for (std::size_t align = 1; align <= 4096; align *= 2) {
        void* p = arena.allocate(3, align);
        CHECK(reinterpret_cast<std::uintptr_t>(p) % align == 0);
    }
}

TEST_CASE("Arena: allocations larger than a block get their own block") {
    keel::Arena arena{64};
    auto big = arena.make_array<char>(10'000);
    big[9'999] = 'x';
    CHECK(big[9'999] == 'x');
    CHECK(arena.bytes_allocated() >= 10'000);
}

TEST_CASE("Arena: reset releases everything") {
    keel::Arena arena;
    static_cast<void>(arena.make_array<char>(5'000));
    arena.reset();
    CHECK(arena.bytes_allocated() == 0);
    CHECK(arena.make<int>(42) != nullptr);
}

TEST_CASE("Arena: copy owns its bytes") {
    keel::Arena arena;
    std::string original = "hello";
    std::string_view copy = arena.copy(original);
    original[0] = 'J';
    CHECK(copy == "hello");
    CHECK(arena.copy("").empty());
}
