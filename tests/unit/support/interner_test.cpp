#include "keel/support.h"

#include <doctest/doctest.h>
#include <string>

TEST_CASE("Interner: same text gives the same symbol, different text a different one") {
    keel::Interner names;
    keel::Symbol a = names.intern("fn");
    CHECK(names.intern(std::string("f") + "n") == a);
    CHECK(names.intern("Fn") != a);
    CHECK(names.size() == 2);
}

TEST_CASE("Interner: empty string and embedded NUL are ordinary symbols") {
    keel::Interner names;
    keel::Symbol empty = names.intern("");
    keel::Symbol nul = names.intern(std::string_view("a\0b", 3));
    CHECK(empty.valid());
    CHECK(names.str(empty).empty());
    CHECK(names.str(nul) == std::string_view("a\0b", 3));
}

TEST_CASE("Interner: owns its copy of the text") {
    keel::Interner names;
    std::string buffer = "count";
    const keel::Symbol sym = names.intern(buffer);
    buffer = "XXXXX";
    CHECK(names.str(sym) == "count");
    CHECK(names.intern("count") == sym);
}

TEST_CASE("Interner: views stay valid as the table grows") {
    keel::Interner names;
    std::string_view first = names.str(names.intern("first"));
    for (int i = 0; i < 10'000; ++i) {
        names.intern("name" + std::to_string(i));
    }
    CHECK(first == "first");
}
