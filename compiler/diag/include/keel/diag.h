// keel/diag.h: the public interface of keel_diag, and the only header other libraries may include.
// Responsibility: diagnostics: the code table, Diagnostic, DiagSink, sorting/dedup, human and JSON
// renderers. Contracts: keel-diagnostics(5), keel-errors(7), docs/architecture/01 §2.
// Implemented by: KEEL-004 (SARIF: KEEL-104).
#pragma once

#include "keel/support.h"

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The one table of diagnostic codes: X(code, default severity, title). Titles must match the
// headings in manual/keel-errors.7.md exactly (law DIAG-003). Codes are never renumbered or reused.
// NOLINTBEGIN(cppcoreguidelines-macro-usage): an X-macro is the single source for enum and tables
#define KEEL_DIAG_CODES(X)                                                                         \
    X(L0001, Error, "unexpected character")                                                        \
    X(L0002, Error, "unterminated string")                                                         \
    X(L0003, Error, "invalid escape")                                                              \
    X(L0004, Error, "literal does not fit its type")                                               \
    X(P0001, Error, "expected expression")                                                         \
    X(P0002, Error, "expected token")                                                              \
    X(P0003, Error, "struct literal in condition")                                                 \
    X(P0004, Error, "contract in wrong position")                                                  \
    X(P0005, Error, "non-associative operators chained")                                           \
    X(P0006, Error, "nested too deeply")                                                           \
    X(N0001, Error, "unknown name")                                                                \
    X(N0002, Error, "duplicate definition")                                                        \
    X(N0003, Error, "private item")                                                                \
    X(N0004, Error, "import cycle")                                                                \
    X(N0005, Error, "`old` outside postcondition")                                                 \
    X(N0006, Error, "`result` outside `ensures`")                                                  \
    X(N0007, Error, "`self` outside a method")                                                     \
    X(T0001, Error, "type mismatch")                                                               \
    X(T0002, Error, "wrong number of arguments")                                                   \
    X(T0003, Error, "not callable")                                                                \
    X(T0004, Error, "unknown field")                                                               \
    X(T0005, Error, "non-exhaustive match")                                                        \
    X(T0006, Error, "assignment to immutable binding")                                             \
    X(T0010, Error, "spec or ghost value in executable code")                                      \
    X(T0011, Error, "trusted-only construct outside trusted code")                                 \
    X(T0012, Error, "spec-only type in executable code")                                           \
    X(T0013, Error, "static assertion failed")                                                     \
    X(T0020, Error, "trait law not proven")                                                        \
    X(O0001, Error, "use of moved value")                                                          \
    X(O0002, Error, "conflicting borrow")                                                          \
    X(O0003, Error, "use while mutably borrowed")                                                  \
    X(O0004, Error, "move while borrowed")                                                         \
    X(O0005, Error, "reference stored in data structure")                                          \
    X(O0006, Error, "returned reference has the wrong source")                                     \
    X(O0007, Error, "cannot move out of this place")                                               \
    X(V0001, Error, "precondition may not hold")                                                   \
    X(V0002, Error, "postcondition may not hold")                                                  \
    X(V0003, Error, "arithmetic overflow possible")                                                \
    X(V0004, Error, "index out of bounds possible")                                                \
    X(V0005, Error, "loop invariant may not hold on entry")                                        \
    X(V0006, Error, "loop invariant may not be preserved")                                         \
    X(V0007, Error, "termination not proven")                                                      \
    X(V0008, Error, "assertion may not hold")                                                      \
    X(V0009, Error, "division by zero possible")                                                   \
    X(V0010, Error, "cast may lose information")                                                   \
    X(V0011, Error, "solver gave up (unknown or timeout)")                                         \
    X(V0012, Error, "type or struct invariant may not hold")                                       \
    X(V0013, Error, "law may not hold")                                                            \
    X(V0014, Error, "`unreachable()` may be reached")                                              \
    X(V0015, Error, "shift amount may be too large")                                               \
    X(V0016, Error, "string slice may split a character")                                          \
    X(C0001, Error, "C compiler failed on generated code")                                         \
    X(C0002, Error, "no `fn main()` to build")                                                     \
    X(C0003, Error, "not available in a freestanding program")                                     \
    X(D0001, Error, "invalid keel.toml")                                                           \
    X(D0002, Error, "unknown key in keel.toml")                                                    \
    X(D0003, Error, "no keel.toml found")                                                          \
    X(F0001, Error, "comment keel fmt cannot keep in place")                                       \
    X(W0001, Warning, "unused variable")                                                           \
    X(W0002, Warning, "unused import")                                                             \
    X(W0003, Warning, "parameter shadowed")                                                        \
    X(W0004, Warning, "unreachable match arm")                                                     \
    X(W0100, Warning, "flaky proof")
// NOLINTEND(cppcoreguidelines-macro-usage)

namespace keel {

enum class Severity : std::uint8_t { Error, Warning, Note };

// NOLINTBEGIN(cppcoreguidelines-macro-usage): the enum is generated from the code table
enum class Code : std::uint16_t { // NOLINT(performance-enum-size): room for > 255 codes over time
#define KEEL_DIAG_ENUM(code, severity, title) code,
    KEEL_DIAG_CODES(KEEL_DIAG_ENUM)
#undef KEEL_DIAG_ENUM
};
// NOLINTEND(cppcoreguidelines-macro-usage)

[[nodiscard]] std::string_view
severity_name(Severity severity) noexcept;                     // "error", "warning", "note"
[[nodiscard]] std::string_view code_name(Code code) noexcept;  // "V0003"
[[nodiscard]] std::string_view code_title(Code code) noexcept; // as in keel-errors(7)
[[nodiscard]] Severity default_severity(Code code) noexcept;
[[nodiscard]] std::optional<Code> code_from_name(std::string_view name) noexcept;
[[nodiscard]] std::span<const Code> all_codes() noexcept; // table order

struct Label {
    Span span;
    std::string text;
    friend bool operator==(const Label&, const Label&) = default;
};

// One problem. `primary == nullopt` means it concerns the whole invocation (e.g. D0003).
// Builders chain: Diagnostic(code, span, "msg").with_label(span, "why").with_help("what to do").
struct Diagnostic {
    Code code;
    Severity severity;
    std::optional<Span> primary;
    std::string message; // one line; renderers turn line breaks into spaces
    std::vector<Label> labels;
    std::vector<std::string> notes;
    std::optional<std::string> help;
    std::vector<std::pair<std::string, std::string>> counterexample; // source order

    Diagnostic(Code what, std::optional<Span> where, std::string text);
    Diagnostic& with_label(Span span, std::string text);
    Diagnostic& with_note(std::string text);
    Diagnostic& with_help(std::string text); // replaces any earlier help
    Diagnostic& with_counterexample(std::string variable, std::string value);

    friend bool operator==(const Diagnostic&, const Diagnostic&) = default;
};

struct SeverityCounts {
    std::size_t errors = 0;
    std::size_t warnings = 0;
    std::size_t notes = 0;
};
[[nodiscard]] SeverityCounts count_severities(std::span<const Diagnostic> diagnostics) noexcept;

// Total order used for output: unlocated first, then file, start, end, code name, then every other
// field. Independent of report order, and consistent with operator== (DIAG-002).
[[nodiscard]] std::strong_ordering compare(const Diagnostic& a, const Diagnostic& b);
[[nodiscard]] inline bool diagnostic_less(const Diagnostic& a, const Diagnostic& b) {
    return compare(a, b) < 0;
}

// What compiler stages see. They never format output.
class DiagSink {
  public:
    DiagSink() = default;
    DiagSink(const DiagSink&) = delete;
    DiagSink& operator=(const DiagSink&) = delete;
    DiagSink(DiagSink&&) = delete;
    DiagSink& operator=(DiagSink&&) = delete;
    virtual ~DiagSink() = default;

    virtual void report(Diagnostic diagnostic) = 0;
    [[nodiscard]] virtual std::size_t error_count() const = 0;
};

class CollectingSink final : public DiagSink {
  public:
    void report(Diagnostic diagnostic) override;
    [[nodiscard]] std::size_t error_count() const override { return count(Severity::Error); }
    [[nodiscard]] std::size_t count(Severity severity) const; // as reported, before dedup
    [[nodiscard]] const std::vector<Diagnostic>& reported() const { return reported_; }
    [[nodiscard]] std::vector<Diagnostic> sorted() const; // sorted, exact duplicates removed

  private:
    std::vector<Diagnostic> reported_;
};

// Renderers print diagnostics in the order given (callers pass CollectingSink::sorted()).
class IDiagRenderer {
  public:
    IDiagRenderer() = default;
    IDiagRenderer(const IDiagRenderer&) = default;
    IDiagRenderer& operator=(const IDiagRenderer&) = default;
    IDiagRenderer(IDiagRenderer&&) = default;
    IDiagRenderer& operator=(IDiagRenderer&&) = default;
    virtual ~IDiagRenderer() = default;
    [[nodiscard]] virtual std::string render(std::span<const Diagnostic> diagnostics,
                                             const SourceMap& sources) const = 0;
};

struct HumanOptions {
    bool color = false; // the driver decides (TTY, NO_COLOR, --color)
};

class HumanRenderer final : public IDiagRenderer {
  public:
    explicit HumanRenderer(HumanOptions options = {}) : options_(options) {}
    [[nodiscard]] std::string render(std::span<const Diagnostic> diagnostics,
                                     const SourceMap& sources) const override;

  private:
    HumanOptions options_;
};

inline constexpr int kDiagSchemaVersion = 1; // keel-diagnostics(5)

class JsonRenderer final : public IDiagRenderer {
  public:
    explicit JsonRenderer(std::string tool_version) : version_(std::move(tool_version)) {}
    [[nodiscard]] std::string render(std::span<const Diagnostic> diagnostics,
                                     const SourceMap& sources) const override;

  private:
    std::string version_;
};

// JSON lines built from several batches (keel fmt: one per file, each with its own SourceMap),
// written with one header and one summary for them all, as keel-diagnostics(5) requires (BUG-0055).
class JsonLog {
  public:
    explicit JsonLog(std::string tool_version) : version_(std::move(tool_version)) {}
    void add(std::span<const Diagnostic> diagnostics, const SourceMap& sources);
    [[nodiscard]] std::string text() const;

  private:
    std::string version_;
    std::string lines_;
    SeverityCounts counts_;
};

// ---- SARIF 2.1.0 (keel-diagnostics(5) SARIF, KEEL-104)

// Where a file of the SourceMap is, as a SARIF artifact location: `uri` relative to the root the
// base id names, or absolute (`file:///...`) with no base id.
struct SarifArtifact {
    std::string uri;
    std::string base_id; // "SRCROOT", "KEELSTD", or empty
};

struct SarifOptions {
    std::string tool_version; // keel's
    std::string docs_url;     // the docs site, ending in `/`: rules' helpUri, informationUri
    std::string root_uri;     // SRCROOT's absolute file:// URI, ending in `/`; empty: no SRCROOT
    // A SourceMap path's artifact. Unset: the path, %XX-encoded, relative to SRCROOT.
    std::function<SarifArtifact(std::string_view path)> locate;
};

// A SARIF log built from one batch of diagnostics or several (keel fmt: one per file, each with
// its own SourceMap), written out as one document.
class SarifLog {
  public:
    explicit SarifLog(SarifOptions options) : options_(std::move(options)) {}
    void add(std::span<const Diagnostic> diagnostics, const SourceMap& sources);
    [[nodiscard]] std::string text() const; // the document, then a newline

  private:
    [[nodiscard]] std::string location(const SourceMap& sm, const Span& s) const;
    SarifOptions options_;
    std::vector<Code> rules_;          // in order of first use
    std::vector<std::string> results_; // each one written
};

class SarifRenderer final : public IDiagRenderer {
  public:
    explicit SarifRenderer(SarifOptions options) : options_(std::move(options)) {}
    [[nodiscard]] std::string render(std::span<const Diagnostic> diagnostics,
                                     const SourceMap& sources) const override;

  private:
    SarifOptions options_;
};

// `path` as a URI reference: each byte outside [A-Za-z0-9-._~/] written %XX.
[[nodiscard]] std::string uri_encode(std::string_view path);

// The anchor of a code's entry in keel-errors(7) on the docs site: its heading `CODE: title` as
// the site's Markdown makes ids (`v0003-arithmetic-overflow-possible`).
[[nodiscard]] std::string errors_anchor(Code code);

} // namespace keel
