// Includes its own public header first, which proves the header is self-contained.
#include "keel/hir.h"

#include <array>
#include <cstddef>
#include <set>
#include <string>
#include <utility>

namespace keel::hir {

namespace {
constexpr std::array<IntInfo, 10> kInts = {{{"i8", 8, true},
                                            {"i16", 16, true},
                                            {"i32", 32, true},
                                            {"i64", 64, true},
                                            {"isize", 64, true},
                                            {"u8", 8, false},
                                            {"u16", 16, false},
                                            {"u32", 32, false},
                                            {"u64", 64, false},
                                            {"usize", 64, false}}};
} // namespace

IntInfo int_info(IntKind kind) noexcept {
    return kInts.at(static_cast<std::size_t>(kind));
}

std::optional<IntKind> int_kind(std::string_view name) noexcept {
    for (std::size_t i = 0; i < kInts.size(); ++i) {
        if (kInts.at(i).name == name) {
            return static_cast<IntKind>(i);
        }
    }
    return std::nullopt;
}

bool fits(IntKind kind, std::uint64_t value, bool negative) noexcept {
    const IntInfo info = int_info(kind);
    if (!info.is_signed) {
        return !negative ? (info.bits == 64 || value < (std::uint64_t{1} << info.bits))
                         : value == 0;
    }
    const std::uint64_t max = (std::uint64_t{1} << (info.bits - 1)) - 1; // 2^(bits-1) - 1
    return value <= max || (negative && value == max + 1);
}

TypeTable::TypeTable() {
    const auto basic = [&](TypeKind k) {
        Type t;
        t.kind = k;
        return intern(t);
    };
    error_ = basic(TypeKind::Error);
    opaque_ = basic(TypeKind::Opaque);
    unit_ = basic(TypeKind::Unit);
    never_ = basic(TypeKind::Never);
    bool_ = basic(TypeKind::Bool);
    str_ = basic(TypeKind::Str);
    byte_ = integer(IntKind::U8);
}

std::vector<std::uint32_t> TypeTable::key(const Type& type) {
    std::vector<std::uint32_t> key = {static_cast<std::uint32_t>(type.kind),
                                      static_cast<std::uint32_t>(type.int_kind),
                                      type.nat ? 1U : 0U,
                                      type.ret.raw(),
                                      static_cast<std::uint32_t>(type.len),
                                      static_cast<std::uint32_t>(type.len >> 32U),
                                      type.is_mut ? 1U : 0U,
                                      type.def.valid() ? type.def.raw() + 1 : 0U};
    for (const TypeId p : type.params) {
        key.push_back(p.raw());
    }
    if (type.kind == TypeKind::Param) { // its name too, for messages: `[u8; N]`, not `[u8; T]`
        for (const char c : type.label) {
            key.push_back(static_cast<unsigned char>(c));
        }
    }
    return key;
}

TypeId TypeTable::intern(const Type& written) {
    Type type = written;
    if (type.kind == TypeKind::Array && type.params.size() == 2) { // its len from its length
        const Type& n = (*this)[type.params[1]];
        type.len = n.kind == TypeKind::Const ? n.len : 0;
    }
    std::vector<std::uint32_t> key = TypeTable::key(type);
    if (const auto it = index_.find(key); it != index_.end()) {
        return it->second;
    }
    types_.push_back(type);
    const TypeId id(static_cast<TypeId::Raw>(types_.size() - 1));
    index_.emplace(std::move(key), id);
    return id;
}

const Type& TypeTable::operator[](TypeId id) const {
    KEEL_ASSERT(id.valid() && id.raw() < types_.size(), "TypeId out of range");
    return types_[id.raw()];
}

TypeId TypeTable::integer(IntKind kind) {
    Type t;
    t.kind = TypeKind::Int;
    t.int_kind = kind;
    return intern(t);
}

TypeId TypeTable::math(bool nat) {
    Type t;
    t.kind = TypeKind::MathInt;
    t.nat = nat;
    return intern(t);
}

namespace {
Type compound(TypeKind kind, TypeId elem) {
    Type t;
    t.kind = kind;
    t.params = {elem};
    return t;
}
} // namespace

TypeId TypeTable::array(TypeId elem, std::uint64_t len) {
    return array_of(elem, constant(len));
}
TypeId TypeTable::array_of(TypeId elem, TypeId length) {
    Type t = compound(TypeKind::Array, elem);
    t.params.push_back(length);
    return intern(t);
}
TypeId TypeTable::constant(std::uint64_t value) {
    Type t;
    t.kind = TypeKind::Const;
    t.len = value;
    return intern(t);
}
TypeId TypeTable::slice(TypeId elem) {
    return intern(compound(TypeKind::Slice, elem));
}
TypeId TypeTable::seq(TypeId elem) {
    return intern(compound(TypeKind::Seq, elem));
}
TypeId TypeTable::set(TypeId elem) {
    return intern(compound(TypeKind::Set, elem));
}
TypeId TypeTable::map(TypeId key, TypeId value) {
    Type t = compound(TypeKind::Map, key);
    t.params.push_back(value);
    return intern(t);
}
TypeId TypeTable::ref(TypeId to, bool is_mut) {
    Type t = compound(TypeKind::Ref, to);
    t.is_mut = is_mut;
    return intern(t);
}
TypeId TypeTable::ptr(TypeId to, bool is_mut) {
    Type t = compound(TypeKind::Ptr, to);
    t.is_mut = is_mut;
    return intern(t);
}
TypeId TypeTable::range(TypeId elem) {
    return intern(compound(TypeKind::Range, elem));
}

TypeId TypeTable::adt(DefId def, std::string name, std::vector<TypeId> args) {
    Type t;
    t.kind = TypeKind::Adt;
    t.def = def;
    t.label = std::move(name);
    t.params = std::move(args);
    return intern(t);
}
TypeId TypeTable::refined(TypeId base, DefId alias, std::string name) {
    Type t = compound(TypeKind::Refined, base);
    t.def = alias;
    t.label = std::move(name);
    return intern(t);
}
TypeId TypeTable::param(std::uint64_t index, std::string name) {
    Type t;
    t.kind = TypeKind::Param;
    t.len = index;
    t.label = std::move(name);
    return intern(t);
}

// NOLINTNEXTLINE(misc-no-recursion): as deep as the type was written
TypeId TypeTable::substitute(TypeId id, const std::vector<TypeId>& args) {
    const Type t = (*this)[id]; // a copy: interning below may grow the table
    if (t.kind == TypeKind::Param) {
        return t.len < args.size() ? args[t.len] : id;
    }
    if (t.params.empty() && !t.ret.valid()) {
        return id;
    }
    Type out = t;
    for (TypeId& p : out.params) {
        p = substitute(p, args);
    }
    if (out.ret.valid()) {
        out.ret = substitute(out.ret, args);
    }
    return intern(out);
}

// NOLINTNEXTLINE(misc-no-recursion): as deep as the type was written
TypeId TypeTable::substituted(TypeId id, const std::vector<TypeId>& args) const {
    const Type& t = (*this)[id];
    if (t.kind == TypeKind::Param) {
        return t.len < args.size() && args[t.len].valid() ? args[t.len] : id;
    }
    if (t.params.empty() && !t.ret.valid()) {
        return id;
    }
    Type out = t;
    for (TypeId& p : out.params) {
        p = substituted(p, args);
    }
    if (out.ret.valid()) {
        out.ret = substituted(out.ret, args);
    }
    if (out.kind == TypeKind::Array && out.params.size() == 2) {
        const Type& n = (*this)[out.params[1]];
        out.len = n.kind == TypeKind::Const ? n.len : 0;
    }
    const auto it = index_.find(key(out));
    return it != index_.end() ? it->second : id;
}

TypeId TypeTable::base(TypeId id) const {
    while ((*this)[id].kind == TypeKind::Refined) {
        id = (*this)[id].params[0];
    }
    return id;
}

// NOLINTNEXTLINE(misc-no-recursion): as deep as the type was written
TypeId TypeTable::strip_refinements(TypeId id) {
    const Type t = (*this)[id];
    if (t.kind == TypeKind::Refined) {
        return strip_refinements(t.params[0]);
    }
    if (!has_refinement(id)) {
        return id;
    }
    Type out = t;
    for (TypeId& p : out.params) {
        p = strip_refinements(p);
    }
    if (out.ret.valid()) {
        out.ret = strip_refinements(out.ret);
    }
    return intern(out);
}

// NOLINTNEXTLINE(misc-no-recursion)
bool TypeTable::has_refinement(TypeId id) const {
    const Type& t = (*this)[id];
    if (t.kind == TypeKind::Refined) {
        return true;
    }
    for (const TypeId p : t.params) {
        if (has_refinement(p)) {
            return true;
        }
    }
    return t.ret.valid() && has_refinement(t.ret);
}

TypeId TypeTable::fn(std::vector<TypeId> params, TypeId ret) {
    Type t;
    t.kind = TypeKind::Fn;
    t.params = std::move(params);
    t.ret = ret;
    return intern(t);
}

// NOLINTNEXTLINE(misc-no-recursion): function types nest only as deep as the source wrote them
std::string TypeTable::name(TypeId id) const {
    const Type& t = (*this)[id];
    switch (t.kind) {
    case TypeKind::Error:
        return "{error}";
    case TypeKind::Opaque:
        return "{not yet typed}";
    case TypeKind::Unit:
        return "()";
    case TypeKind::Never:
        return "never";
    case TypeKind::Bool:
        return "bool";
    case TypeKind::Str:
        return "str";
    case TypeKind::Int:
        return std::string(int_info(t.int_kind).name);
    case TypeKind::MathInt:
        return t.nat ? "nat" : "int";
    case TypeKind::Array:
        return "[" + name(t.params[0]) + "; " + (t.params.size() > 1 ? name(t.params[1]) : "?") +
               "]";
    case TypeKind::Slice:
        return "[" + name(t.params[0]) + "]";
    case TypeKind::Ref: { // `& &u8`, as it must be written: `&&` is the logical operator
        const std::string inner = name(t.params[0]);
        const std::string_view sep = !t.is_mut && inner.starts_with('&') ? " " : "";
        return (t.is_mut ? "&mut " : "&") + std::string(sep) + inner;
    }
    case TypeKind::Ptr:
        return (t.is_mut ? "*mut " : "*") + name(t.params[0]);
    case TypeKind::Range:
        return "Range<" + name(t.params[0]) + ">";
    case TypeKind::Fn: {
        std::string out = "fn(";
        for (std::size_t i = 0; i < t.params.size(); ++i) {
            out += (i == 0 ? "" : ", ") + name(t.params[i]);
        }
        return out + ") -> " + name(t.ret);
    }
    case TypeKind::Adt: {
        std::string out = t.label;
        for (std::size_t i = 0; i < t.params.size(); ++i) {
            out += (i == 0 ? "<" : ", ") + name(t.params[i]);
        }
        return t.params.empty() ? out : out + ">";
    }
    case TypeKind::Refined:
    case TypeKind::Param:
        return t.label;
    case TypeKind::Const:
        return std::to_string(t.len);
    case TypeKind::Seq:
        return "seq<" + name(t.params[0]) + ">";
    case TypeKind::Set:
        return "set<" + name(t.params[0]) + ">";
    case TypeKind::Map:
        return "map<" + name(t.params[0]) + ", " + name(t.params[1]) + ">";
    }
    return "?";
}

std::string_view spec_op_name(SpecOp op) noexcept {
    switch (op) {
    case SpecOp::SeqUpdate:
        return "seq.update";
    case SpecOp::SeqPush:
        return "seq.push";
    case SpecOp::SeqConcat:
        return "seq.concat";
    case SpecOp::SeqEmpty:
        return "seq.empty";
    case SpecOp::SeqOf:
        return "seq.of";
    case SpecOp::SetContains:
        return "set.contains";
    case SpecOp::SetInsert:
        return "set.insert";
    case SpecOp::SetRemove:
        return "set.remove";
    case SpecOp::SetSubset:
        return "set.subset";
    case SpecOp::SetEmpty:
        return "set.empty";
    case SpecOp::MapContains:
        return "map.contains";
    case SpecOp::MapInsert:
        return "map.insert";
    case SpecOp::MapRemove:
        return "map.remove";
    case SpecOp::MapKeys:
        return "map.keys";
    case SpecOp::MapEmpty:
        return "map.empty";
    }
    return "?";
}

namespace {

// A type's parameters are known by whether their arguments need dropping, which is all the answer
// depends on: no substituting, so a const module will do.
// NOLINTNEXTLINE(misc-no-recursion): as deep as the type
bool drops(const Module& m, TypeId t, const std::vector<bool>& args,
           std::set<std::pair<DefId, std::vector<bool>>>& seen) {
    const Type& x = m.types[t];
    switch (x.kind) {
    case TypeKind::Param:
        return x.len < args.size() && args[x.len];
    case TypeKind::Array:
    case TypeKind::Refined:
        return drops(m, x.params[0], args, seen);
    case TypeKind::Adt: {
        const auto a = m.adts.find(x.def);
        if (a == m.adts.end()) {
            return false;
        }
        // Its own drop, or a Vec's or Box's buffer to free. A Reg, std.mmio(3)'s device register,
        // holds nothing of the program's.
        if (a->second.drop.valid() || a->second.builtin == Builtin::Vec ||
            a->second.builtin == Builtin::Box) {
            return true;
        }
        std::vector<bool> inner;
        inner.reserve(x.params.size());
        for (const TypeId p : x.params) {
            inner.push_back(drops(m, p, args, seen));
        }
        if (!seen.emplace(x.def, inner).second) {
            return false; // a type within itself: its other parts decide
        }
        for (const AdtField& f : a->second.fields) {
            if (drops(m, f.type, inner, seen)) {
                return true;
            }
        }
        for (const AdtVariant& v : a->second.variants) {
            for (const TypeId p : v.payload) {
                if (drops(m, p, inner, seen)) {
                    return true;
                }
            }
        }
        return false;
    }
    case TypeKind::Error:
    case TypeKind::Opaque:
    case TypeKind::Unit:
    case TypeKind::Never:
    case TypeKind::Bool:
    case TypeKind::Str:
    case TypeKind::Int:
    case TypeKind::MathInt:
    case TypeKind::Fn:
    case TypeKind::Slice:
    case TypeKind::Ref:
    case TypeKind::Ptr: // owns nothing: dropping one drops nothing (keel-trusted(7))
    case TypeKind::Range:
    case TypeKind::Seq:
    case TypeKind::Set:
    case TypeKind::Map:
    case TypeKind::Const:
        return false;
    }
    return false;
}

} // namespace

bool needs_drop(const Module& module, TypeId t) {
    std::set<std::pair<DefId, std::vector<bool>>> seen;
    return drops(module, t, {}, seen);
}

bool field_needs_drop(const Module& module, TypeId t, std::size_t field) {
    const Type& x = module.types[module.types.base(t)];
    const auto a = module.adts.find(x.def);
    if (x.kind != TypeKind::Adt || a == module.adts.end() || field >= a->second.fields.size()) {
        return false;
    }
    std::set<std::pair<DefId, std::vector<bool>>> seen;
    std::vector<bool> args;
    args.reserve(x.params.size());
    for (const TypeId p : x.params) {
        args.push_back(drops(module, p, {}, seen));
    }
    return drops(module, a->second.fields[field].type, args, seen);
}

std::string_view mode_name(Mode mode) noexcept {
    switch (mode) {
    case Mode::Exec:
        return "exec";
    case Mode::Ghost:
        return "ghost";
    case Mode::Spec:
        return "spec";
    }
    return "?";
}

void close_instances(Module& module) {
    TypeTable& types = module.types;
    // Each new instance may hold others; a type within itself at a larger type would go on
    // without end, so past this many types the rest stay as they are.
    const std::size_t limit = types.size() * 4 + 100000;
    for (std::size_t i = 0; i < types.size() && types.size() < limit; ++i) {
        const Type t = types[TypeId(static_cast<TypeId::Raw>(i))]; // a copy: interning grows
        if (t.kind != TypeKind::Adt || t.params.empty()) {
            continue;
        }
        const auto a = module.adts.find(t.def);
        if (a == module.adts.end()) {
            continue;
        }
        const Adt adt = a->second;
        for (const AdtField& f : adt.fields) {
            (void)types.substitute(f.type, t.params);
        }
        for (const AdtVariant& v : adt.variants) {
            for (const TypeId p : v.payload) {
                (void)types.substitute(p, t.params);
            }
        }
    }
}

} // namespace keel::hir
