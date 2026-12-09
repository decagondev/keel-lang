// One compilation of a project, and what the editor asks of it: the names in it, hover,
// definitions, rename and each function's proof status (keel-lsp(1), KEEL-102). Internal to
// keel_lsp.
#pragma once

#include "keel/driver.h"
#include "keel/lsp.h"

#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace keel::lsp {

// One name in the project's source, and what it names: a use, or a declaration's own name.
struct Occurrence {
    Span span;
    resolve::DefId def;
};

struct Analysis {
    driver::CompilerContext ctx;
    driver::PipelineResult result = driver::PipelineResult::Completed;
    std::string load_error;              // the project could not be read: nothing else is valid
    std::size_t front_errors = 0;        // errors the front end reported
    std::vector<Occurrence> occurrences; // sorted by file, then position

    [[nodiscard]] std::optional<FileId> file(const std::string& path) const;
    // The innermost name whose span holds `offset` (its end included), or null.
    [[nodiscard]] const Occurrence* at(FileId file, std::uint32_t offset) const;
    [[nodiscard]] bool front_end_clean() const;
};

// Compiles `project` through the front end, then, with `prove`, proves it as keel prove does.
[[nodiscard]] std::unique_ptr<Analysis> analyze(const driver::Project& project,
                                                const driver::OpenText& open,
                                                const driver::Toolchain& tools,
                                                const proof::Options* prove);

// The project's own files, as keel lsp publishes for: absolute paths, so not std's.
[[nodiscard]] bool own_file(std::string_view path);

// Where `def` is declared, when it is in the project's own files.
[[nodiscard]] std::optional<Span> definition(const Analysis& a, resolve::DefId def);

// What hovering over a name of `def` shows, as Markdown.
[[nodiscard]] std::string hover(const Analysis& a, resolve::DefId def);

// ---- Rename (keel-lsp(1) Rename)

struct Edit {
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    std::string text;
};
using FileEdits = std::map<std::string, std::vector<Edit>>; // by absolute path, sorted

// Why `def` cannot be renamed, or nothing when it can.
[[nodiscard]] std::optional<std::string> cannot_rename(const Analysis& a, resolve::DefId def);

// The edits renaming `def` to `name`, checked by compiling the renamed project; or why not.
[[nodiscard]] std::variant<FileEdits, std::string> rename(const Analysis& a, resolve::DefId def,
                                                          const std::string& name,
                                                          const driver::Project& project,
                                                          const driver::OpenText& open,
                                                          const driver::Toolchain& tools);

// ---- Proof status (keel-lsp(1) Proving)

enum class Proof : std::uint8_t { Proving, Proven, Cached, Empty, Failed, Trusted, Blocked };

struct FnStatus {
    std::string name; // `max`, `Ring.push`
    Span span;        // the item
    Proof status = Proof::Proving;
    std::int64_t ms = 0;            // Proven: the solver's time, summed
    std::vector<std::string> codes; // Failed: each obligation's code, in order
};

// The functions, lemmas and laws of `file`, in order, with their status in `a`: a proven
// analysis, or with `proven` false one whose proving is not done yet.
[[nodiscard]] std::vector<FnStatus> statuses(const Analysis& a, FileId file, bool proven);

[[nodiscard]] std::string lens_title(const FnStatus& s); // `proven in 12 ms`
[[nodiscard]] std::string_view status_word(Proof p);     // `proven`, for keel/proofStatus

} // namespace keel::lsp
