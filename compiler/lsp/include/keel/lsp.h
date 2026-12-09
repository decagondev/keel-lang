// keel/lsp.h: the public interface of keel_lsp, and the only header other libraries may include.
// Responsibility: Language server over stdio, reusing the driver pipeline.
// Design: docs/architecture/12-tooling.md §3 · Spec: manual/keel-lsp.1.md · Implemented by:
// KEEL-102
#pragma once

#include "keel/driver.h"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace keel::lsp {

// ---- JSON (RFC 8259), as JSON-RPC carries it

// NOLINTBEGIN(misc-no-recursion): a value holds values; copying and comparing recurse
class Json {
  public:
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>; // in order; keys unique
    enum class Kind : std::uint8_t { Null, Bool, Int, Number, String, Array, Object };

    Json() = default;                                // null
    Json(std::nullptr_t) {}                          // NOLINT(google-explicit-constructor): a value
    Json(bool b) : v_(b) {}                          // NOLINT(google-explicit-constructor)
    Json(std::int64_t i) : v_(i) {}                  // NOLINT(google-explicit-constructor)
    Json(int i) : v_(std::int64_t{i}) {}             // NOLINT(google-explicit-constructor)
    Json(std::uint32_t i) : v_(std::int64_t{i}) {}   // NOLINT(google-explicit-constructor)
    Json(double d) : v_(d) {}                        // NOLINT(google-explicit-constructor)
    Json(std::string s) : v_(std::move(s)) {}        // NOLINT(google-explicit-constructor)
    Json(std::string_view s) : v_(std::string(s)) {} // NOLINT(google-explicit-constructor)
    Json(const char* s) : v_(std::string(s)) {}      // NOLINT(google-explicit-constructor)
    Json(Array a) : v_(std::move(a)) {}              // NOLINT(google-explicit-constructor)
    Json(Object o) : v_(std::move(o)) {}             // NOLINT(google-explicit-constructor)

    [[nodiscard]] Kind kind() const noexcept { return static_cast<Kind>(v_.index()); }
    [[nodiscard]] bool is_null() const noexcept { return kind() == Kind::Null; }
    // Null when this is not of that kind.
    [[nodiscard]] const bool* boolean() const { return std::get_if<bool>(&v_); }
    [[nodiscard]] const std::int64_t* integer() const { return std::get_if<std::int64_t>(&v_); }
    [[nodiscard]] const std::string* string() const { return std::get_if<std::string>(&v_); }
    [[nodiscard]] const Array* array() const { return std::get_if<Array>(&v_); }
    [[nodiscard]] const Object* object() const { return std::get_if<Object>(&v_); }
    [[nodiscard]] std::optional<double> number() const; // an Int or a Number

    // An object's member; null when this is no object or has no such key.
    [[nodiscard]] const Json* get(std::string_view key) const;
    // Sets an object's member, keeping the place of one it replaces. This must be an object.
    Json& set(std::string key, Json value);

    friend bool operator==(const Json&, const Json&) = default;

  private:
    std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, Array, Object> v_;
};
// NOLINTEND(misc-no-recursion)

// The value `text` holds, or nothing with `error` saying why. Nesting deeper than 512 is refused.
[[nodiscard]] std::optional<Json> parse_json(std::string_view text, std::string* error = nullptr);
// `value` as compact JSON. A number that is not finite is written `null`.
[[nodiscard]] std::string dump(const Json& value);

// ---- Base protocol: messages framed by headers

// The next message's content, or nothing at the end of `in` or after a header keel cannot read
// (no Content-Length, or more than 64 MiB).
[[nodiscard]] std::optional<std::string> read_message(std::istream& in);
void write_message(std::ostream& out, std::string_view content); // and flushes

// ---- Positions (keel-lsp(1) Positions)

enum class Encoding : std::uint8_t { Utf16, Utf8 };

struct Position {
    std::uint32_t line = 0;
    std::uint32_t character = 0;
    friend bool operator==(const Position&, const Position&) = default;
};

// A text's lines, for turning byte offsets into protocol positions and back. Lines end at "\n",
// "\r\n" or "\r", as the protocol says.
class LineIndex {
  public:
    explicit LineIndex(std::string text);
    // `offset` past the end is the end; inside a UTF-8 character, that character's start.
    [[nodiscard]] Position position(std::uint32_t offset, Encoding enc) const;
    // A line past the last is the end; a character past its line's end is that end; inside a
    // character (half a UTF-16 surrogate pair), that character's start.
    [[nodiscard]] std::uint32_t offset(Position pos, Encoding enc) const;
    [[nodiscard]] const std::string& text() const noexcept { return text_; }

  private:
    [[nodiscard]] std::uint32_t line_end(std::size_t line) const; // before its line break
    std::string text_;
    std::vector<std::uint32_t> starts_;
};

// ---- URIs: file:// only

// The absolute path a file URI names, its %XX decoded; nothing for any other URI.
[[nodiscard]] std::optional<std::string> uri_to_path(std::string_view uri);
// The file URI of an absolute path, with each byte outside [A-Za-z0-9-._~/] written %XX.
[[nodiscard]] std::string path_to_uri(std::string_view path);

// ---- The server

// keel lsp: serves the editor speaking on `in` and `out` until `exit`, or the end of `in`.
// Returns the exit status of keel-lsp(1). `tools` gives the passes and the solver.
[[nodiscard]] int serve(std::istream& in, std::ostream& out, const driver::Toolchain& tools);

} // namespace keel::lsp
