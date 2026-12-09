#pragma once
// keel-audit(1) (KEEL-087): what a checked program takes on trust, and how much of it there is.
#include "keel/driver.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace keel::driver {

struct AuditItem {
    std::string kind; // "trusted fn", "trusted block", "assume", "extern fn", "device address",
                      // "trusted struct"
    std::string name; // the function it is or is in; a type's name
    std::string file; // as diagnostics show it
    std::uint32_t line = 0;
    std::uint32_t lines = 0; // its code lines
    bool compiler_written = false;
};

// The program's modules, or the std modules it uses.
struct AuditPart {
    std::vector<std::string> modules; // std's, by name; empty for the program
    std::vector<AuditItem> items;     // by file, then line
    std::size_t trusted_lines = 0;    // code lines inside an item, each once
    std::size_t code_lines = 0;       // lines with something but whitespace and comments
    [[nodiscard]] double percent() const;
};

struct Audit {
    std::string name;      // the package's, or the file's stem
    bool std_only = false; // --std: there is no program part
    AuditPart program;
    AuditPart stdlib;
    std::size_t compiler_c_lines = 0; // the C keel writes for compiler-written functions
};

// Collects the audit of a context that checked without errors: every unit's items and
// statements, and each use of std.mmio's `at` from the program's code.
[[nodiscard]] Audit collect_audit(const CompilerContext& ctx, std::string name, bool std_only);

[[nodiscard]] std::string audit_text(const Audit& a);
[[nodiscard]] std::string percent_text(double p); // one decimal: `13.3`
[[nodiscard]] std::string audit_json(const Audit& a);

} // namespace keel::driver
