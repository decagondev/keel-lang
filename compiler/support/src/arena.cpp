#include "keel/support.h"

#include <cstring>

namespace keel {

Arena::Arena(std::size_t block_size) noexcept : block_size_(block_size == 0 ? 1 : block_size) {}

void* Arena::bump(std::size_t size, std::size_t align) noexcept {
    if (cur_ == nullptr) {
        return nullptr;
    }
    void* p = cur_;
    auto space = static_cast<std::size_t>(end_ - cur_);
    if (std::align(align, size, p, space) == nullptr) {
        return nullptr;
    }
    cur_ = static_cast<std::byte*>(p) + size;
    used_ += size;
    return p;
}

void* Arena::allocate(std::size_t size, std::size_t align) {
    KEEL_ASSERT(align != 0 && (align & (align - 1)) == 0, "alignment must be a power of two");
    KEEL_ASSERT(size <= std::numeric_limits<std::size_t>::max() - align, "allocation too large");
    if (void* p = bump(size, align)) {
        return p;
    }
    // size + align bytes always fit `size` bytes at `align`, whatever the block's own alignment.
    const std::size_t bytes = std::max(block_size_, size + align);
    // NOLINTNEXTLINE(*-avoid-c-arrays): raw block storage. Out of memory aborts.
    blocks_.push_back(std::make_unique_for_overwrite<std::byte[]>(bytes));
    cur_ = blocks_.back().get();
    end_ = cur_ + bytes;
    void* p = bump(size, align);
    KEEL_ASSERT(p != nullptr, "a fresh block must fit the request");
    return p;
}

std::string_view Arena::copy(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    auto* p = static_cast<char*>(allocate(text.size(), 1));
    std::memcpy(p, text.data(), text.size());
    return {p, text.size()};
}

void Arena::reset() noexcept {
    blocks_.clear();
    cur_ = end_ = nullptr;
    used_ = 0;
}

} // namespace keel
