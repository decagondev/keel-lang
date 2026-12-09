// Internal text helpers for renderers (not part of the public interface).
#pragma once

#include <string>
#include <string_view>

namespace keel::diag_text {

// Valid UTF-8 copy of `s`: every byte that is not part of a well-formed sequence (overlong forms,
// surrogates and code points above U+10FFFF included) becomes U+FFFD.
[[nodiscard]] std::string sanitize_utf8(std::string_view s);

// `s` as JSON string content (no surrounding quotes). Input must already be valid UTF-8.
[[nodiscard]] std::string json_escape(std::string_view s);

// For terminals: valid UTF-8, with control characters except tab shown as U+FFFD, so that text
// from source files cannot inject terminal escape sequences.
[[nodiscard]] std::string printable(std::string_view s);

// Display width of a line prefix: one column per UTF-8 character, tabs four.
[[nodiscard]] std::size_t display_width(std::string_view s);

// Tabs replaced by four spaces (to match display_width).
[[nodiscard]] std::string expand_tabs(std::string_view s);

} // namespace keel::diag_text
