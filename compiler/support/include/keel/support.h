// keel/support.h: the public interface of keel_support, and the only header other libraries may
// include. Responsibility: foundation types: assertions, typed IDs, Arena, Interner/Symbol, Span,
// SourceMap, Result<T,E>. Contracts: docs/architecture/01-support-and-diagnostics.md §1.1 · Laws:
// §3 (SUP-*). Implemented by: KEEL-003. No exceptions, no RTTI (ADR-0010).
#pragma once

#include <algorithm>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// ------------------------------------------------------------------------------------------------
// Assertions. KEEL_ASSERT is compiled out unless KEEL_ASSERTIONS=1, so `cond` must have no side
// effects. KEEL_UNREACHABLE always aborts.

namespace keel::detail {
[[noreturn]] void assertion_failed(const char* file, int line, const char* expr,
                                   const char* msg) noexcept;
} // namespace keel::detail

namespace keel {
// Called by a failed KEEL_ASSERT or KEEL_UNREACHABLE instead of the default (print, then abort).
// It must not return; if it does, the process aborts. The driver installs one that reports an
// internal compiler error and exits 3 (keel(1) EXIT STATUS). Returns the previous handler.
using AssertionHandler = void (*)(const char* file, int line, const char* expr, const char* msg);
AssertionHandler set_assertion_handler(AssertionHandler handler) noexcept;
} // namespace keel

// Macros, not functions: they need __FILE__, __LINE__ and #cond, and must compile out entirely.
#ifndef KEEL_ASSERTIONS // set by linking keel_support; a TU guessing 0 is an ODR bug (BUG-0012)
#error "KEEL_ASSERTIONS undefined: link keel_support instead of only adding its include directory"
#endif
// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#if KEEL_ASSERTIONS
#define KEEL_ASSERT(cond, msg)                                                                     \
    ((cond) ? static_cast<void>(0)                                                                 \
            : ::keel::detail::assertion_failed(__FILE__, __LINE__, #cond, msg))
#else
#define KEEL_ASSERT(cond, msg) static_cast<void>(sizeof(cond)) // type-checked, never evaluated
#endif
#define KEEL_UNREACHABLE(msg)                                                                      \
    ::keel::detail::assertion_failed(__FILE__, __LINE__, "unreachable", msg)
// NOLINTEND(cppcoreguidelines-macro-usage)

namespace keel {

// ------------------------------------------------------------------------------------------------
// Id<Tag>: a typed 32-bit index. Default-constructed IDs are invalid. Distinct tags never mix.

template <class Tag> class Id {
  public:
    using Raw = std::uint32_t;
    constexpr Id() noexcept = default;
    constexpr explicit Id(Raw raw) noexcept : raw_(raw) {}
    [[nodiscard]] constexpr Raw raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool valid() const noexcept { return raw_ != kInvalid; }
    friend constexpr auto operator<=>(const Id&, const Id&) noexcept = default;

  private:
    static constexpr Raw kInvalid = std::numeric_limits<Raw>::max();
    Raw raw_ = kInvalid;
};

using FileId = Id<struct FileTag>;
using Symbol = Id<struct SymbolTag>;
using DefId = Id<struct DefTag>; // a definition (keel_resolve hands them out; HIR refers to them)

// ------------------------------------------------------------------------------------------------
// Arena: bump allocator. Never runs destructors, so only trivially destructible types may live in
// it.

template <class T>
concept ArenaAllocatable = std::is_trivially_destructible_v<T>;

class Arena {
  public:
    static constexpr std::size_t kDefaultBlockSize = std::size_t{64} * 1024;

    explicit Arena(std::size_t block_size = kDefaultBlockSize) noexcept;
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    Arena(Arena&&) noexcept = default;
    Arena& operator=(Arena&&) noexcept = default;
    ~Arena() = default;

    // `align` must be a power of two. The memory is uninitialized.
    [[nodiscard]] void* allocate(std::size_t size, std::size_t align);

    template <ArenaAllocatable T, class... Args> [[nodiscard]] T* make(Args&&... args) {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): the arena owns it; no destructor runs
        return ::new (allocate(sizeof(T), alignof(T))) T(std::forward<Args>(args)...);
    }

    template <ArenaAllocatable T> [[nodiscard]] std::span<T> make_array(std::size_t n) {
        // T is often a pointer (an array of child nodes): its own size is what we want here.
        constexpr std::size_t kSize = sizeof(T); // NOLINT(bugprone-sizeof-expression)
        KEEL_ASSERT(n <= std::numeric_limits<std::size_t>::max() / kSize, "array size overflow");
        T* p = static_cast<T*>(allocate(kSize * n, alignof(T)));
        std::uninitialized_value_construct_n(p, n);
        return {p, n};
    }

    [[nodiscard]] std::string_view copy(std::string_view text);
    void reset() noexcept;
    [[nodiscard]] std::size_t bytes_allocated() const noexcept { return used_; }

  private:
    [[nodiscard]] void* bump(std::size_t size, std::size_t align) noexcept;

    std::size_t block_size_;
    // Raw block storage; a C array of bytes is exactly what is meant here.
    std::vector<std::unique_ptr<std::byte[]>> blocks_; // NOLINT(*-avoid-c-arrays)
    std::byte* cur_ = nullptr;
    std::byte* end_ = nullptr;
    std::size_t used_ = 0;
};

// ------------------------------------------------------------------------------------------------
// Interner: text <-> Symbol. Views returned by str() are stable for the interner's lifetime.

class Interner {
  public:
    Symbol
    intern(std::string_view text); // not [[nodiscard]]: pre-interning keywords is a valid use
    [[nodiscard]] std::string_view str(Symbol sym) const;
    [[nodiscard]] Symbol find(std::string_view text) const; // invalid if never interned
    [[nodiscard]] std::size_t size() const noexcept { return strings_.size(); }

  private:
    Arena arena_;
    std::vector<std::string_view> strings_;
    std::unordered_map<std::string_view, Symbol> index_;
};

// ------------------------------------------------------------------------------------------------
// Span: a byte range in one file. 12 bytes; line/column are computed only when printing.

struct Span {
    FileId file;
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;

    [[nodiscard]] constexpr std::uint32_t len() const noexcept { return hi - lo; }
    [[nodiscard]] constexpr bool contains(const Span& other) const noexcept {
        return file == other.file && lo <= other.lo && other.hi <= hi;
    }
    [[nodiscard]] constexpr Span merge(const Span& other) const noexcept {
        KEEL_ASSERT(file == other.file, "cannot merge spans from different files");
        return {file, std::min(lo, other.lo), std::max(hi, other.hi)};
    }
    friend constexpr bool operator==(const Span&, const Span&) noexcept = default;
};

// ------------------------------------------------------------------------------------------------
// SourceMap: owns source text; maps byte offsets <-> 1-based line/column (columns count UTF-8
// characters). Line tables are built lazily and thread-safely on first use.

struct LineCol {
    std::uint32_t line = 0;
    std::uint32_t col = 0;
    friend constexpr auto operator<=>(const LineCol&, const LineCol&) noexcept = default;
};

class SourceMap {
  public:
    SourceMap();
    SourceMap(SourceMap&&) noexcept;
    SourceMap& operator=(SourceMap&&) noexcept;
    SourceMap(const SourceMap&) = delete;
    SourceMap& operator=(const SourceMap&) = delete;
    ~SourceMap();

    [[nodiscard]] FileId add(std::string path, std::string text);
    [[nodiscard]] std::size_t file_count() const noexcept { return files_.size(); }
    [[nodiscard]] std::string_view path(FileId file) const;
    [[nodiscard]] std::string_view text(FileId file) const;

    // `offset <= text(file).size()`. An offset inside a multi-byte character maps to that
    // character.
    [[nodiscard]] LineCol line_col(FileId file, std::uint32_t offset) const;
    // Inverse of line_col on character boundaries; nullopt if the position does not exist.
    [[nodiscard]] std::optional<std::uint32_t> offset(FileId file, LineCol pos) const;
    [[nodiscard]] std::uint32_t line_count(FileId file) const;
    // Text of a 1-based line without its line ending (\n, and a preceding \r).
    [[nodiscard]] std::string_view line_text(FileId file, std::uint32_t line) const;

  private:
    struct File;
    [[nodiscard]] const File& get(FileId file) const;
    std::vector<std::unique_ptr<File>> files_;
};

// ------------------------------------------------------------------------------------------------
// Result<T, E>: a value or an error, never both. Build from a T, or from keel::err(e).

struct Unit {
    friend constexpr bool operator==(Unit, Unit) noexcept = default;
};

template <class E> struct Err {
    E error;
};

template <class E> [[nodiscard]] constexpr Err<std::decay_t<E>> err(E&& error) {
    return {std::forward<E>(error)};
}

template <class T, class E> class [[nodiscard]] Result {
  public:
    constexpr Result(T value) // NOLINT(google-explicit-constructor): `return value;` must work
        : state_(std::in_place_index<0>, std::move(value)) {}
    template <class G>
        requires std::constructible_from<E, G>
    constexpr Result(Err<G> e) // NOLINT(google-explicit-constructor): `return err(e);` must work
        : state_(std::in_place_index<1>, std::move(e.error)) {}

    [[nodiscard]] constexpr bool ok() const noexcept { return state_.index() == 0; }
    constexpr explicit operator bool() const noexcept { return ok(); }

    [[nodiscard]] constexpr T& value() & { return *checked_value(); }
    [[nodiscard]] constexpr const T& value() const& { return *checked_value(); }
    [[nodiscard]] constexpr T&& value() && { return std::move(*checked_value()); }
    [[nodiscard]] constexpr const E& error() const& {
        KEEL_ASSERT(!ok(), "error() called on a successful Result");
        return *std::get_if<1>(&state_);
    }
    template <class U> [[nodiscard]] constexpr T value_or(U&& fallback) const& {
        return ok() ? *std::get_if<0>(&state_) : static_cast<T>(std::forward<U>(fallback));
    }

  private:
    constexpr T* checked_value() {
        KEEL_ASSERT(ok(), "value() called on an error Result");
        return std::get_if<0>(&state_);
    }
    constexpr const T* checked_value() const {
        KEEL_ASSERT(ok(), "value() called on an error Result");
        return std::get_if<0>(&state_);
    }
    std::variant<T, E> state_;
};

// ---- Hashing (KEEL-038)

// The SHA-256 of `data` (FIPS 180-4), as 64 lowercase hex digits: the name of a content-addressed
// cache entry.
[[nodiscard]] std::string sha256_hex(std::string_view data);

// ---- Parallel work (KEEL-035)

// A fixed number of workers that run independent tasks. run() calls task(worker, i) once for
// every i in [0, tasks), on workers numbered 0..size()-1, each taking the next unstarted task in
// order; it returns when all are done. A task may own per-worker state through `worker` (a solver
// each, say), since one worker runs one task at a time. With one worker everything runs on the
// calling thread, in order.
class ThreadPool {
  public:
    explicit ThreadPool(unsigned workers) : workers_(workers == 0 ? 1 : workers) {}
    [[nodiscard]] unsigned size() const noexcept { return workers_; }
    void run(std::size_t tasks,
             const std::function<void(unsigned worker, std::size_t task)>& task) const;

    // The number of hardware threads, at least 1: the default worker count.
    [[nodiscard]] static unsigned hardware() noexcept;

  private:
    unsigned workers_;
};

} // namespace keel

template <class Tag> struct std::hash<keel::Id<Tag>> {
    std::size_t operator()(keel::Id<Tag> id) const noexcept {
        return std::hash<std::uint32_t>{}(id.raw());
    }
};
