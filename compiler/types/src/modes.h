// modes.h: private to keel_types. The mode pass (KEEL-022), run by check() after typing.
#pragma once

#include "keel/types.h"

namespace keel::types {

// Gives every expression its Mode in `typing.modes` and reports T0010 and T0012 (keel-contracts(7)
// MODES). Skips items with syntax errors, as check() does.
void check_modes(const ast::Module& module, const resolve::Resolution& resolution,
                 const Interner& names, Typing& typing, DiagSink& diags);

} // namespace keel::types
