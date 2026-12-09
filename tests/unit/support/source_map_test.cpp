#include "keel/support.h"

#include <doctest/doctest.h>

using keel::LineCol;

TEST_CASE("SourceMap: files are dense and keep path and text") {
    keel::SourceMap sm;
    keel::FileId a = sm.add("a.kl", "x");
    keel::FileId b = sm.add("b.kl", "y");
    CHECK(a.raw() == 0);
    CHECK(b.raw() == 1);
    CHECK(sm.path(b) == "b.kl");
    CHECK(sm.text(a) == "x");
    CHECK(sm.file_count() == 2);
}

TEST_CASE("SourceMap: line_col is 1-based and splits at newline") {
    keel::SourceMap sm;
    keel::FileId f = sm.add("t.kl", "ab\ncd\n\nz");
    CHECK(sm.line_col(f, 0) == LineCol{1, 1});
    CHECK(sm.line_col(f, 2) == LineCol{1, 3}); // the '\n' itself
    CHECK(sm.line_col(f, 3) == LineCol{2, 1});
    CHECK(sm.line_col(f, 6) == LineCol{3, 1}); // empty line
    CHECK(sm.line_col(f, 8) == LineCol{4, 2}); // end of file
    CHECK(sm.line_count(f) == 4);
    CHECK(sm.line_text(f, 2) == "cd");
    CHECK(sm.line_text(f, 3).empty());
}

TEST_CASE("SourceMap: columns count UTF-8 characters, not bytes") {
    keel::SourceMap sm;
    keel::FileId f = sm.add("u.kl", "é = 1 // ⟂"); // é is 2 bytes, ⟂ is 3 bytes
    CHECK(sm.line_col(f, 2) == LineCol{1, 2});     // the space after é
    CHECK(sm.line_col(f, 10) == LineCol{1, 10});   // ⟂ starts at byte 10, character 10
}

TEST_CASE("SourceMap: CRLF keeps \\r as the last character of the line") {
    keel::SourceMap sm;
    keel::FileId f = sm.add("w.kl", "a\r\nb");
    CHECK(sm.line_col(f, 3) == LineCol{2, 1});
    CHECK(sm.line_text(f, 1) == "a"); // line_text drops the trailing \r for display
}

TEST_CASE("SourceMap: offset inverts line_col and rejects positions that do not exist") {
    keel::SourceMap sm;
    keel::FileId f = sm.add("t.kl", "ab\ncé");
    CHECK(sm.offset(f, {2, 2}) == 4u);
    CHECK(sm.offset(f, {2, 3}) == 6u); // end of file
    CHECK(!sm.offset(f, {2, 4}).has_value());
    CHECK(!sm.offset(f, {3, 1}).has_value());
    CHECK(!sm.offset(f, {1, 0}).has_value());
    CHECK(!sm.offset(f, {0, 1}).has_value());
}

TEST_CASE("SourceMap: empty file has one empty line") {
    keel::SourceMap sm;
    keel::FileId f = sm.add("e.kl", "");
    CHECK(sm.line_col(f, 0) == LineCol{1, 1});
    CHECK(sm.line_count(f) == 1);
}
