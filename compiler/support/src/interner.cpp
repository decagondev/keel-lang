#include "keel/support.h"

namespace keel {

Symbol Interner::intern(std::string_view text) {
    if (auto it = index_.find(text); it != index_.end()) {
        return it->second;
    }
    KEEL_ASSERT(strings_.size() < std::numeric_limits<Symbol::Raw>::max(), "too many symbols");
    const std::string_view owned = arena_.copy(text); // keys must outlive the caller's buffer
    const Symbol sym{static_cast<Symbol::Raw>(strings_.size())};
    strings_.push_back(owned);
    index_.emplace(owned, sym);
    return sym;
}

Symbol Interner::find(std::string_view text) const {
    const auto it = index_.find(text);
    return it == index_.end() ? Symbol{} : it->second;
}

std::string_view Interner::str(Symbol sym) const {
    KEEL_ASSERT(sym.valid() && sym.raw() < strings_.size(), "symbol from another interner?");
    return strings_[sym.raw()];
}

} // namespace keel
