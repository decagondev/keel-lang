// keel-layout(7) @repr(C): sizes and alignments as C lays them out on LP64 targets (KEEL-083).
// Every build checks these numbers against the C compiler's (cgen's _Static_assert).
#include "keel/hir.h"

namespace keel::hir {

namespace {

std::uint64_t round_up(std::uint64_t n, std::uint64_t to) {
    return to == 0 ? n : (n + to - 1) / to * to;
}

} // namespace

// NOLINTNEXTLINE(misc-no-recursion): as deep as the types nest, which are finite
std::optional<Layout> layout(const Module& module, TypeId t) {
    const Type& x = module.types[t];
    switch (x.kind) {
    case TypeKind::Int: {
        const std::uint64_t bytes = int_info(x.int_kind).bits / 8;
        return Layout{.size = bytes, .align = bytes};
    }
    case TypeKind::Bool:
        return Layout{.size = 1, .align = 1};
    case TypeKind::Ptr:
        return Layout{.size = 8, .align = 8};
    case TypeKind::Array: {
        if (x.len == 0) {
            return std::nullopt;
        }
        const auto e = layout(module, x.params[0]);
        if (!e) {
            return std::nullopt;
        }
        return Layout{.size = e->size * x.len, .align = e->align};
    }
    case TypeKind::Adt: {
        const auto it = module.adts.find(x.def);
        if (it != module.adts.end() && it->second.builtin == Builtin::Reg && x.params.size() == 1) {
            return layout(module, x.params[0]); // std.mmio(3): a register is its T
        }
        if (it == module.adts.end() || !it->second.repr_c || !x.params.empty()) {
            return std::nullopt;
        }
        const Adt& a = it->second;
        if (a.is_enum) { // fieldless: a C enum
            return Layout{.size = 4, .align = 4};
        }
        Layout out{.size = 0, .align = 1};
        for (const AdtField& f : a.fields) {
            const auto fl = layout(module, f.type);
            if (!fl) {
                return std::nullopt;
            }
            const std::uint64_t al = a.packed ? 1 : fl->align;
            out.size = round_up(out.size, al) + fl->size;
            out.align = std::max(out.align, al);
        }
        out.align = std::max<std::uint64_t>(out.align, a.align);
        out.size = round_up(out.size, out.align);
        return out;
    }
    case TypeKind::Error:
    case TypeKind::Opaque:
    case TypeKind::Never:
    case TypeKind::Unit:
    case TypeKind::Str:
    case TypeKind::MathInt:
    case TypeKind::Fn:
    case TypeKind::Slice:
    case TypeKind::Ref:
    case TypeKind::Range:
    case TypeKind::Refined:
    case TypeKind::Param:
    case TypeKind::Seq:
    case TypeKind::Set:
    case TypeKind::Map:
    case TypeKind::Const:
        return std::nullopt;
    }
    return std::nullopt;
}

} // namespace keel::hir
