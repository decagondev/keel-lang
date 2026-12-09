// Unit tests for keel::sha256_hex (KEEL-038): the NIST FIPS 180-4 example vectors, and lengths
// around the padding boundaries.
#include "keel/support.h"

#include <doctest/doctest.h>

#include <set>
#include <string>

TEST_CASE("sha256: the NIST example vectors") {
    CHECK(keel::sha256_hex("") ==
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(keel::sha256_hex("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(keel::sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(keel::sha256_hex("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
                           "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu") ==
          "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    CHECK(keel::sha256_hex(std::string(1000000, 'a')) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("sha256: every length around a block boundary hashes differently") {
    std::set<std::string> seen;
    for (std::size_t n = 50; n < 140; ++n) {
        const std::string h = keel::sha256_hex(std::string(n, 'x'));
        CHECK(h.size() == 64);
        CHECK(seen.insert(h).second);
    }
    CHECK(keel::sha256_hex(std::string("a\0b", 3)) != keel::sha256_hex("ab")); // NUL bytes count
}
