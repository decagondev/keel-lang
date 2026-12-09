// keel-errors(7), embedded (KEEL-103), and its entries as plain text for `keel explain`.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace keel::driver {

// The whole of manual/keel-errors.7.md, as it was when keel was built.
[[nodiscard]] std::string_view errors_manual() noexcept;

struct ErrorEntry {
    std::string code;  // "V0003"
    std::string title; // "arithmetic overflow possible"
    std::string text;  // the body as plain text: no `**`, links as their text, examples indented
};

// The entry `### CODE: title` of `manual`, up to the next heading; none if there is no such entry.
[[nodiscard]] std::optional<ErrorEntry> error_entry(std::string_view manual, std::string_view code);

} // namespace keel::driver
