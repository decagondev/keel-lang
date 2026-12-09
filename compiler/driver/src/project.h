// A package's modules on disk (keel-modules(7)), shared by keel check and keel lsp's projects.
// Internal to the driver.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace keel::driver {

struct ModuleFile {
    std::filesystem::path path;
    std::string name; // `net.ipv4` for src/net/ipv4.kl
};

// Every `.kl` file under `root`'s directory but `root` itself, each a module named by its path,
// in path order, so the result does not depend on the order the file system lists them. Nothing,
// with the offending file in `bad` and the bad segment in `segment`, when a path segment is not a
// name.
[[nodiscard]] std::optional<std::vector<ModuleFile>>
module_files(const std::filesystem::path& root, std::filesystem::path& bad, std::string& segment);

// A module path segment: a name (keel-lexical(7)).
[[nodiscard]] bool is_module_name(std::string_view s);

} // namespace keel::driver
