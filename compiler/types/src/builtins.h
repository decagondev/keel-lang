// builtins.h: private to keel_types. The W1 built-in module std.io (std.io(3)), shared by the
// checker (signatures) and lowering (HIR Builtin nodes). It becomes std/io.kl with KEEL-025.
#pragma once

#include "keel/ast.h"
#include "keel/resolve.h"

#include <array>
#include <optional>
#include <string_view>

namespace keel::types {

enum class BuiltinParam : std::uint8_t { Str, U64, I64 };

struct BuiltinFn {
    std::string_view name;
    BuiltinParam param; // every W1 std.io function takes one argument and returns ()
};

inline constexpr std::array<BuiltinFn, 7> kStdIo{{
    {"print", BuiltinParam::Str},
    {"println", BuiltinParam::Str},
    {"eprintln", BuiltinParam::Str},
    {"print_u64", BuiltinParam::U64},
    {"println_u64", BuiltinParam::U64},
    {"print_i64", BuiltinParam::I64},
    {"println_i64", BuiltinParam::I64},
}};

inline std::optional<BuiltinFn> std_io_function(std::string_view name) {
    for (const BuiltinFn& f : kStdIo) {
        if (f.name == name) {
            return f;
        }
    }
    return std::nullopt;
}

// Is `base` the name of a `use std.io` import?
inline bool is_std_io(const ast::Expr& base, const resolve::Resolution& r, const Interner& names) {
    if (base.kind != ast::ExprKind::Name) {
        return false;
    }
    const resolve::Use* use = r.use_of(&base);
    if (use == nullptr || !use->def.valid() || r.defs[use->def].kind != resolve::DefKind::Import ||
        r.defs[use->def].decl == nullptr) {
        return false;
    }
    const auto& item = *static_cast<const ast::Item*>(r.defs[use->def].decl);
    if (item.kind != ast::ItemKind::Use) {
        return false;
    }
    const auto& path = ast::as<ast::UseItem>(item).path;
    return path.size() == 2 && names.str(path[0].name) == "std" && names.str(path[1].name) == "io";
}

} // namespace keel::types
