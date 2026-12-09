// keel_lsp's protocol pieces (keel-lsp(1), KEEL-102): JSON, framing, positions, URIs.
#include "keel/lsp.h"

#include <doctest/doctest.h>

#include <sstream>
#include <string>

using keel::lsp::dump;
using keel::lsp::Encoding;
using keel::lsp::Json;
using keel::lsp::LineIndex;
using keel::lsp::parse_json;
using keel::lsp::Position;

TEST_CASE("json: the values of RFC 8259, read and written") {
    const std::optional<Json> v =
        parse_json(R"( {"a": [1, -2, 3.5, 1e2, true, false, null], "b": {"c": "x\ny"}} )");
    REQUIRE(v.has_value());
    CHECK(dump(*v) == R"({"a":[1,-2,3.5,100.0,true,false,null],"b":{"c":"x\ny"}})");
    CHECK(v->get("a")->array()->size() == 7);
    CHECK(*v->get("a")->array()->at(0).integer() == 1);
    CHECK(v->get("a")->array()->at(3).integer() == nullptr); // 1e2 is a Number, not an Int
    CHECK(*v->get("a")->array()->at(3).number() == 100.0);
    CHECK(*v->get("b")->get("c")->string() == "x\ny");
    CHECK(v->get("z") == nullptr);
    CHECK(Json(1).get("a") == nullptr); // not an object
}

TEST_CASE("json: escapes, \\u with surrogate pairs, and control characters written escaped") {
    CHECK(*parse_json(R"("\u00e9\ud83d\ude00\/\b\f\t")")->string() == "é😀/\b\f\t");
    CHECK(*parse_json(R"("\ud800")")->string() == "\xEF\xBF\xBD"); // a lone surrogate: U+FFFD
    CHECK(*parse_json(R"("\ud800\u0041")")->string() == "\xEF\xBF\xBD"
                                                        "A");
    CHECK(dump(Json(std::string("a\"\\\x01"))) == R"("a\"\\\u0001")");
    CHECK(dump(Json(std::string("tab\there"))) == R"("tab\there")");
}

TEST_CASE("json: what is not JSON is refused, saying where") {
    for (const char* bad : {"", "{", "[1,]", R"({"a" 1})", "01", "1.", "-", "tru", R"("a)",
                            "\"\x01\"", R"("\q")", "{1: 2}", "[1] 2", R"("\u12")", "nul", "1e"}) {
        std::string why;
        CHECK_MESSAGE(!parse_json(bad, &why).has_value(), bad);
        CHECK(why.find("at byte") != std::string::npos);
    }
}

TEST_CASE("json: nesting is bounded, so no input can exhaust the stack") {
    CHECK(parse_json(std::string(512, '[') + std::string(512, ']')).has_value());
    CHECK(!parse_json(std::string(600, '[') + std::string(600, ']')).has_value());
    CHECK(!parse_json(std::string(100000, '[')).has_value());
}

TEST_CASE("json: a key given twice keeps its first place and its last value") {
    const std::optional<Json> v = parse_json(R"({"a":1,"b":2,"a":3})");
    REQUIRE(v.has_value());
    CHECK(dump(*v) == R"({"a":3,"b":2})");
    Json o(Json::Object{});
    o.set("x", 1).set("y", 2).set("x", 5);
    CHECK(dump(o) == R"({"x":5,"y":2})");
}

TEST_CASE("json: integers beyond 64 bits, and numbers that are not finite") {
    CHECK(parse_json("9223372036854775807")->integer() != nullptr);
    CHECK(parse_json("9223372036854775808")->integer() == nullptr); // a Number then
    CHECK(dump(Json(1.0 / 0.0)) == "null");
}

TEST_CASE("framing: Content-Length headers, any case, other headers ignored") {
    std::istringstream in(
        "Content-Length: 2\r\n\r\n{}content-length:3\r\nContent-Type: x\r\n\r\n[1]");
    CHECK(keel::lsp::read_message(in) == "{}");
    CHECK(keel::lsp::read_message(in) == "[1]");
    CHECK(!keel::lsp::read_message(in).has_value()); // the end
    std::ostringstream out;
    keel::lsp::write_message(out, "{\"a\":1}");
    CHECK(out.str() == "Content-Length: 7\r\n\r\n{\"a\":1}");
}

TEST_CASE("framing: a header keel cannot read, or a short body, ends the input") {
    std::istringstream no_length("Content-Type: x\r\n\r\n{}");
    CHECK(!keel::lsp::read_message(no_length).has_value());
    std::istringstream bad_number("Content-Length: 1x\r\n\r\n{}");
    CHECK(!keel::lsp::read_message(bad_number).has_value());
    std::istringstream huge("Content-Length: 99999999999\r\n\r\n{}");
    CHECK(!keel::lsp::read_message(huge).has_value());
    std::istringstream short_body("Content-Length: 10\r\n\r\n{}");
    CHECK(!keel::lsp::read_message(short_body).has_value());
    // A length with a non-digit is refused, even when the bytes that follow would fit a misreading
    // of it (`1/` read as 10 - 1 = 9).
    std::istringstream not_digits("Content-Length: 1/\r\n\r\n123456789");
    CHECK(!keel::lsp::read_message(not_digits).has_value());
    std::istringstream no_colon("garbage\r\n\r\n{}");
    CHECK(!keel::lsp::read_message(no_colon).has_value());
}

TEST_CASE(
    "positions: lines end at \\n, \\r\\n and \\r, and characters count UTF-16 units or bytes") {
    const LineIndex t("ab\r\ncd\ref\n\xF0\x9F\x98\x80"
                      "x\xC3\xA9y");
    CHECK(t.position(0, Encoding::Utf16) == Position{0, 0});
    CHECK(t.position(4, Encoding::Utf16) == Position{1, 0});
    CHECK(t.position(7, Encoding::Utf16) == Position{2, 0});
    CHECK(t.position(10, Encoding::Utf16) == Position{3, 0});
    CHECK(t.position(14, Encoding::Utf16) == Position{3, 2}); // after the emoji: two units
    CHECK(t.position(14, Encoding::Utf8) == Position{3, 4});
    CHECK(t.position(17, Encoding::Utf16) == Position{3, 4}); // after é
    CHECK(t.position(17, Encoding::Utf8) == Position{3, 7});
    CHECK(t.position(12, Encoding::Utf16) == Position{3, 0});  // inside the emoji: its start
    CHECK(t.position(3, Encoding::Utf16) == Position{0, 2});   // inside \r\n: the line's end
    CHECK(t.position(999, Encoding::Utf16) == Position{3, 5}); // past the end: the end
    CHECK(t.position(13, Encoding::Utf8) == Position{3, 0});   // inside it, in UTF-8 too
    CHECK(t.offset({3, 2}, Encoding::Utf16) == 14);
    CHECK(t.offset({3, 1}, Encoding::Utf16) == 10);  // half a surrogate pair: the character
    CHECK(t.offset({0, 99}, Encoding::Utf16) == 2);  // past the line's end: its end
    CHECK(t.offset({99, 0}, Encoding::Utf16) == 18); // past the last line: the end
    CHECK(t.offset({3, 7}, Encoding::Utf8) == 17);
}

TEST_CASE("positions: an empty text, and one that ends in a line break") {
    const LineIndex empty("");
    CHECK(empty.position(0, Encoding::Utf16) == Position{0, 0});
    CHECK(empty.offset({0, 5}, Encoding::Utf16) == 0);
    const LineIndex nl("a\n");
    CHECK(nl.position(2, Encoding::Utf16) == Position{1, 0});
    CHECK(nl.offset({1, 0}, Encoding::Utf16) == 2);
}

TEST_CASE("uris: file URIs to paths and back, %XX decoded and written") {
    using keel::lsp::path_to_uri;
    using keel::lsp::uri_to_path;
    CHECK(uri_to_path("file:///home/a%20b/x.kl") == "/home/a b/x.kl");
    CHECK(uri_to_path("FILE:///x.kl") == "/x.kl");
    CHECK(uri_to_path("file://localhost/x.kl") == "/x.kl");
    CHECK(uri_to_path("file:///x.kl?q#f") == "/x.kl");
    CHECK(uri_to_path("file:///%zz") == "/%zz"); // not an escape: kept
    CHECK(!uri_to_path("file://other/x.kl").has_value());
    CHECK(!uri_to_path("https://example.org/x.kl").has_value());
    CHECK(!uri_to_path("untitled:Untitled-1").has_value());
    CHECK(path_to_uri("/home/a b/é.kl") == "file:///home/a%20b/%C3%A9.kl");
    CHECK(uri_to_path(path_to_uri("/a b/c#d?e%f")) == "/a b/c#d?e%f");
}

TEST_CASE("serve: initialize, shutdown and exit, with nothing on stdout but messages") {
    const auto framed = [](const std::string& body) {
        return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    };
    std::istringstream in(
        framed(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}})") +
        framed(R"({"jsonrpc":"2.0","method":"initialized","params":{}})") +
        framed(R"({"jsonrpc":"2.0","id":2,"method":"shutdown"})") +
        framed(R"({"jsonrpc":"2.0","method":"exit"})"));
    std::ostringstream out;
    CHECK(keel::lsp::serve(in, out, keel::driver::Toolchain{}) == 0);
    std::istringstream back(out.str());
    const std::optional<std::string> init = keel::lsp::read_message(back);
    REQUIRE(init.has_value());
    const std::optional<Json> j = parse_json(*init);
    REQUIRE(j.has_value());
    CHECK(*j->get("result")->get("capabilities")->get("positionEncoding")->string() == "utf-16");
    CHECK(keel::lsp::read_message(back) == R"({"jsonrpc":"2.0","id":2,"result":null})");
    CHECK(!keel::lsp::read_message(back).has_value());
}
