// keel-agents(7), embedded (KEEL-105): what `keel guide` prints, and the AGENTS.md `keel new`
// writes from it. Internal to the driver.
#pragma once

#include <string>
#include <string_view>

namespace keel::driver {

// The whole of manual/keel-agents.7.md, as it was when keel was built.
[[nodiscard]] std::string_view agents_manual() noexcept;

// `page` as `keel guide` prints it: without its front matter and its `<!-- test: ... -->` lines,
// starting at its `# ` title.
[[nodiscard]] std::string guide_text(std::string_view page);

// The body of `page`'s section `## title`, up to the next `## `, without the blank lines around
// it; empty if there is none.
[[nodiscard]] std::string guide_section(std::string_view page, std::string_view title);

// The AGENTS.md of a new package `name` (keel-new(1)): a pointer to `keel guide`, then the
// guide's THE LOOP and RULES, word for word.
[[nodiscard]] std::string agents_md(std::string_view page, std::string_view name);

} // namespace keel::driver
