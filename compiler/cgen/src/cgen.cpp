// Includes its own public header first, which proves the header is self-contained.
#include "keel/cgen.h"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <utility>

// The C backend (docs/architecture/09-codegen.md section 3). The mapping table there is part of
// the trusted base, and so is this file. Three rules keep the C free of undefined behaviour and
// in Keel's evaluation order:
//
//  1. Every call is a statement whose result goes into a temporary, so operands and arguments
//     never contain a call: C's unspecified order of evaluation has nothing to reorder.
//  2. Operations proven not to overflow (V0003) are plain C. Narrow types promote to int, which
//     cannot overflow either, since the result fits the narrow type.
//  3. What C leaves undefined and Keel defines is done in unsigned 64-bit arithmetic: the
//     wrapping operators and shifts. Converting the result back to a signed type is
//     implementation-defined in C11 (modulo on gcc and clang), not undefined.

namespace keel::cgen {

std::string c_identifier(std::string_view name) {
    std::string out;
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        out += ok ? c : '_';
    }
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) {
        out.insert(out.begin(), '_');
    }
    return out;
}

namespace {

// The package's part of every C name, `keel_<package>_...`: its name, with a `_` after it when it
// is the first word of a name the runtime or the backend uses (`keel_test_main`,
// `keel_std_io_print`, `keel_panic_str`, `keel_arr4_u32`), so no package's names meet them: a
// package `test` has `keel_test__main`.
std::string package_part(std::string_view name) {
    static const std::set<std::string, std::less<>> taken = {
        "panic",  "unreachable", "trap", "write", "std",   "program", "test",
        "expect", "str",         "eq",   "slice", "match", "rt"};
    std::string n = c_identifier(name);
    const bool array = n.size() > 3 && n.starts_with("arr") && n[3] >= '0' && n[3] <= '9';
    return taken.contains(n) || array ? n + "_" : n;
}

// A C string literal holding exactly `bytes`: printable ASCII as itself, everything else (and
// `"`, `\`, `?`, which could start a trigraph) as a three-digit octal escape.
std::string c_string(const std::string& bytes) {
    std::string out = "\"";
    for (const char c : bytes) {
        const auto u = static_cast<unsigned char>(c);
        if (u >= 0x20 && u < 0x7F && c != '"' && c != '\\' && c != '?') {
            out += c;
        } else {
            out += '\\';
            out += static_cast<char>('0' + ((u >> 6) & 7));
            out += static_cast<char>('0' + ((u >> 3) & 7));
            out += static_cast<char>('0' + (u & 7));
        }
    }
    return out + "\"";
}

// `c` without one pair of parentheses around all of it, if it has one: `if ((a == b))` is a
// warning in clang (-Wparentheses-equality), which -Werror builds of the generated C must not get.
std::string bare(const std::string& c) {
    if (c.size() < 2 || c.front() != '(' || c.back() != ')') {
        return c;
    }
    int depth = 0;
    for (std::size_t i = 0; i + 1 < c.size(); ++i) {
        if (c[i] == '(') {
            ++depth;
        } else if (c[i] == ')') {
            --depth;
        }
        if (depth == 0) {
            return c; // `(a) + (b)`: the first `(` closes before the end
        }
    }
    return c.substr(1, c.size() - 2);
}

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): one emission
class Emitter {
  public:
    Emitter(const hir::Module& m, const Interner& names, const SourceMap& sources, const Options& o)
        : m_(&m), names_(&names), sources_(&sources), opts_(&o), module_(package_part(o.module)) {
        for (const hir::Function& f : m.functions) {
            fns_[f.def] = &f;
            if (f.is_test()) {
                tests_.emplace(&f, tests_.size()); // numbered in source order
            }
        }
        for (const hir::Const& c : m.consts) {
            consts_[c.def] = &c;
        }
    }

    Output run() {
        Output o;
        std::string decls;
        std::string defs;
        std::string exports;
        const std::string stored = layout_prelude();
        if (opts_->freestanding) {
            heap_uses();
        }
        std::string entry; // keel_program_main's body (keel-functions(7) ENTRY POINT)
        for (const hir::Function& f : m_->functions) {
            if (f.is_extern) { // C's: declared, bound to its symbol (keel-trusted(7) EXTERN C)
                decls += signature(f) + " __asm__(KEEL_SYM(\"" + name(f) + "\"));\n";
                continue;
            }
            decls += fn_attrs(f) + linkage(f) + signature(f) + ";\n";
            out_.clear();
            function(f);
            defs += out_;
            if (!f.export_name.empty()) {
                decls += exported(f) + ";\n";
                out_.clear();
                export_wrapper(f);
                exports += out_;
            }
            if (name(f) == "main" && f.module == 0 && opts_->freestanding) {
                hosted_only("`fn main()`", f.span); // a freestanding program exports its entry
            } else if (name(f) == "main" && f.module == 0 && !opts_->tests) { // the root's main
                entry = entry_point(f);
                o.has_main = !entry.empty();
            }
        }
        const std::string harness = opts_->tests ? test_harness() : "";
        o.c = "/* Generated by keel "
              "from " +
              opts_->source_path +
              ". Do not edit: change the .kl file. */\n#include \"keel_rt.h\"\n\n" +
              (typedefs_.empty() ? "" : typedefs_ + "\n") +
              (equalities_.empty() ? "" : equalities_ + "\n") +
              (stored.empty() ? "" : stored + "\n") + decls + "\n" +
              (drops_.empty() ? "" : drops_ + "\n") + defs + exports;
        if (o.has_main) {
            o.c += "void keel_program_main(void) {\n" + entry + "}\n";
        }
        if (opts_->freestanding) {
            o.c += panic_hook();
        }
        o.hosted_only = std::move(hosted_only_);
        if (opts_->tests) {
            o.c += harness;
            o.has_main = true;
        }
        o.problems = std::move(problems_);
        return o;
    }

  private:
    // ---- Names and types

    [[nodiscard]] std::string name(const hir::Function& f) const {
        return f.name.valid() ? std::string(names_->str(f.name)) : "";
    }
    // `keel_<package>_<fn>` for the root's, `keel_<package>_<module>__<fn>` for another module's
    // (`util.num` is `util_num`; the double `_` keeps `a.b_c` and `a_b.c` apart) (KEEL-025).
    [[nodiscard]] std::string mangled(const hir::Function& f) {
        if (const auto t = tests_.find(&f); t != tests_.end()) {
            return "keel_" + module_ + "_" + scope(f.module) + "test_" + std::to_string(t->second);
        }
        const std::string owner = f.owner.empty() ? "" : c_identifier(f.owner) + "__"; // BUG-0040
        return "keel_" + module_ + "_" + scope(f.module) + owner + c_identifier(name(f)) +
               instance_part(f);
    }
    // A generic instance's part of its C name: its type arguments as their C types spell them,
    // module and all, `___u32_` for `<u32>`, `___moves__Reported__std__alloc__SysAlloc_` for
    // `<Reported, SysAlloc>`. The displayed `instance` names a struct without its module, so two
    // modules' private `Reported`s once gave two instances one C name (BUG-0085). An argument
    // with no C spelling (a spec type, in an instance that is erased) keeps its displayed name.
    std::string instance_part(const hir::Function& f) {
        if (f.instance_args.empty()) {
            return f.instance.empty() ? "" : "__" + c_identifier(f.instance);
        }
        std::string out = "__";
        for (std::size_t i = 0; i < f.instance_args.size(); ++i) {
            const hir::TypeId a = f.instance_args[i];
            const std::size_t problems = problems_.size();
            std::string s = spelling(a);
            if (problems_.size() != problems) { // not a problem in a name: no C type is made
                problems_.resize(problems);
                s = c_identifier(m_->types.name(a));
            }
            out += (i == 0 ? "_" : "__") + s;
        }
        return out + "_";
    }
    // A module's part of a C name: "" for the root, `util__num__` for `util.num`.
    [[nodiscard]] std::string scope(std::uint32_t module) const {
        const std::string& mod = module < m_->modules.size() ? m_->modules[module] : "";
        std::string out;
        for (const char c : mod) {
            out += c == '.' ? std::string("__") : c_identifier(std::string_view(&c, 1));
        }
        return out.empty() ? "" : out + "__";
    }
    [[nodiscard]] std::string mangled_main() const { return "keel_" + module_ + "_main"; }

    // keel_program_main's body for the root's main, or empty if it has none of the three forms
    // (keel-functions(7) ENTRY POINT): `fn main()`, `fn main() -> i32` and `fn main(args: &[str])
    // -> i32` (KEEL-110). The runtime keeps argc and argv; keel_args checks they are UTF-8.
    std::string entry_point(const hir::Function& f) {
        const hir::Type& ret = m_->types[f.ret];
        const bool status = ret.kind == hir::TypeKind::Int && ret.int_kind == hir::IntKind::I32;
        if (f.params.empty() && ret.kind == hir::TypeKind::Unit) {
            return "    " + mangled_main() + "();\n";
        }
        if (f.params.empty() && status) {
            return "    keel_exit(" + mangled_main() + "());\n";
        }
        if (f.params.size() == 1 && status) {
            const hir::TypeId p = (*m_)[f.params[0]].type;
            const hir::Type& r = m_->types[p];
            if (r.kind == hir::TypeKind::Ref && !r.params.empty() &&
                m_->types[r.params[0]].kind == hir::TypeKind::Slice &&
                m_->types[m_->types[r.params[0]].params[0]].kind == hir::TypeKind::Str) {
                return "    uint64_t n = 0;\n    keel_str* a = keel_args(&n);\n    keel_exit(" +
                       mangled_main() + "((" + ctype(p) + "){a, n}));\n";
            }
        }
        return {};
    }

    // A local's C name: its Keel name and its LocalId, so no C keyword and no shadowing.
    [[nodiscard]] std::string local(hir::LocalId id) const {
        const hir::Local& l = (*m_)[id];
        const std::string base = l.name.valid() ? c_identifier(names_->str(l.name)) : "t";
        return base + "_" + std::to_string(id.raw());
    }

    [[nodiscard]] const hir::Type& ty(hir::TypeId t) const { return m_->types[t]; }

    // NOLINTNEXTLINE(misc-no-recursion): an array's element type
    std::string ctype(hir::TypeId t) {
        const hir::Type& x = ty(t);
        switch (x.kind) {
        case hir::TypeKind::Unit:
        case hir::TypeKind::Never:
            return "void";
        case hir::TypeKind::Bool:
            return "bool";
        case hir::TypeKind::Str:
            return "keel_str";
        case hir::TypeKind::Int: {
            const hir::IntInfo info = hir::int_info(x.int_kind);
            return std::string(info.is_signed ? "int" : "uint") + std::to_string(info.bits) + "_t";
        }
        case hir::TypeKind::Array:
            return array_type(t);
        case hir::TypeKind::Ref:
            if (ty(x.params[0]).kind == hir::TypeKind::Slice) {
                return slice_type(ty(x.params[0]).params[0]); // &[T] and &mut [T]: a fat pointer
            }
            return ctype(x.params[0]) + "*";
        case hir::TypeKind::Ptr: // keel-trusted(7): an address; `*T` and `*mut T` alike in C
            return ctype(x.params[0]) + "*";
        case hir::TypeKind::Slice: // only behind a reference: what a slicing `a[i..j]` makes
            return slice_type(x.params[0]);
        case hir::TypeKind::Adt:
            return adt_type(t);
        case hir::TypeKind::Refined: // a refinement is proven, so its values are the base's
            return ctype(x.params[0]);
        case hir::TypeKind::Error:
        case hir::TypeKind::Opaque:
        case hir::TypeKind::MathInt:
        case hir::TypeKind::Fn:
        case hir::TypeKind::Range:
        case hir::TypeKind::Param:
        case hir::TypeKind::Seq: // spec-only: erased before codegen (T0012 in compiled code)
        case hir::TypeKind::Set:
        case hir::TypeKind::Map:
        case hir::TypeKind::Const:
            break;
        }
        problems_.push_back("no C type for " + m_->types.name(t));
        return "int";
    }

    // A C-identifier spelling of a type, for the names of the structs below: `u32`, `arr4_u32`,
    // `slice_arr4_u32`, `ref_u8`.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string spelling(hir::TypeId t) {
        const hir::Type& x = ty(t);
        switch (x.kind) {
        case hir::TypeKind::Int:
            return std::string(hir::int_info(x.int_kind).name);
        case hir::TypeKind::Bool:
            return "bool";
        case hir::TypeKind::Str:
            return "str";
        case hir::TypeKind::Array:
            return "arr" + std::to_string(x.len) + "_" + spelling(x.params[0]);
        case hir::TypeKind::Slice:
            return "slice_" + spelling(x.params[0]);
        case hir::TypeKind::Ref:
            return ty(x.params[0]).kind == hir::TypeKind::Slice ? spelling(x.params[0])
                                                                : "ref_" + spelling(x.params[0]);
        case hir::TypeKind::Ptr:
            return "ptr_" + spelling(x.params[0]);
        case hir::TypeKind::Adt: {
            std::string n = scope(adt(x.def).module) + c_identifier(names_->str(adt(x.def).name));
            for (const hir::TypeId a : x.params) {
                n += "_" + spelling(a); // Option<u32>: Option_u32
            }
            return n;
        }
        case hir::TypeKind::Refined:
            return spelling(x.params[0]);
        case hir::TypeKind::Unit: // a type argument: Result<(), u8> is Result_unit_u8
            return "unit";
        case hir::TypeKind::Const: // a const argument: Buf<64> is Buf_64 (KEEL-125)
            return std::to_string(x.len);
        case hir::TypeKind::Never:
        case hir::TypeKind::Error:
        case hir::TypeKind::Opaque:
        case hir::TypeKind::MathInt:
        case hir::TypeKind::Fn:
        case hir::TypeKind::Range:
        case hir::TypeKind::Seq:
        case hir::TypeKind::Set:
        case hir::TypeKind::Map:
        case hir::TypeKind::Param:
            break;
        }
        problems_.push_back("no C type for an element of type " + m_->types.name(t));
        return "x";
    }

    // `[T; n]` is a struct around a C array, so it is passed, returned and assigned by value. C has
    // no zero-length arrays: `[T; 0]` holds one unused element.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string array_type(hir::TypeId t) {
        const std::string n = "keel_" + spelling(t);
        if (defined_.insert(n).second) {
            const hir::Type& x = ty(t);
            const std::string elem = ctype(x.params[0]); // its typedef first
            typedefs_ += "typedef struct " + n + " {\n    " + elem + " v[" +
                         std::to_string(x.len == 0 ? 1 : x.len) + "];\n} " + n + ";\n";
        }
        return n;
    }

    // `&[T]` and `&mut [T]`: the first element and the length. The same struct for both: C's
    // `const` would add nothing the proofs have not already shown.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string slice_type(hir::TypeId elem) {
        const std::string n = "keel_slice_" + spelling(elem);
        if (defined_.insert(n).second) {
            const std::string e = ctype(elem);
            typedefs_ += "typedef struct " + n + " {\n    " + e + "* ptr;\n    uint64_t len;\n} " +
                         n + ";\n";
        }
        return n;
    }

    // ---- Structs and enums (KEEL-057; docs/architecture/09-codegen.md section 10)

    [[nodiscard]] const hir::Adt& adt(DefId def) const { return m_->adts.at(def); }

    // A field's or variant's C name: its Keel name, with `_` after one that C or the runtime's
    // headers reserve (`int`, `default`, `bool`, `stdout`).
    [[nodiscard]] std::string member(Symbol name) const {
        static const std::set<std::string, std::less<>> reserved = {
            "auto",    "break",  "case",     "char",   "const",    "continue", "default",
            "do",      "double", "else",     "enum",   "extern",   "float",    "for",
            "goto",    "if",     "inline",   "int",    "long",     "register", "restrict",
            "return",  "short",  "signed",   "sizeof", "static",   "struct",   "switch",
            "typedef", "union",  "unsigned", "void",   "volatile", "while",    "bool",
            "true",    "false",  "stdin",    "stdout", "stderr",   "errno",    "tag",
            "as"};
        const std::string n = c_identifier(names_->str(name));
        return reserved.contains(n) ? n + "_" : n;
    }

    // A payload's or field's type in the instance `of` (Option<u32>'s T is u32, Buf<64>'s
    // `[u8; N]` is `[u8; 64]`, KEEL-125).
    hir::TypeId instance_type(hir::TypeId p, hir::TypeId of) {
        const hir::TypeId t = m_->types.substituted(p, ty(of).params);
        if (ty(t).kind == hir::TypeKind::Param) {
            problems_.push_back("a type parameter with no type argument in " + m_->types.name(of));
        }
        return t;
    }

    // A struct is a C struct of its fields, in order; an enum a tag and a union of one struct
    // per variant with a payload (`_0`, `_1`, ...). One typedef per instance, after the types it
    // contains. A unit field or payload has no member; a struct with no member holds one unused
    // byte (C has no empty structs).
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string adt_type(hir::TypeId t) {
        const std::string n = "keel_" + module_ + "_" + spelling(t);
        if (defined_.contains(n)) {
            return n;
        }
        defined_.insert(n);
        const hir::Adt& a = adt(ty(t).def);
        if (a.builtin != hir::Builtin::None) { // a type the compiler represents itself
            builtin_type(t, n, a);
            return n;
        }
        std::string body;
        if (!a.is_enum) {
            for (const hir::AdtField& f : a.fields) {
                const hir::TypeId ft = instance_type(f.type, t);
                if (!unit(ft)) {
                    body += "    " + ctype(ft) + " " + member(f.name) + ";\n";
                }
            }
            if (body.empty()) {
                body = "    uint8_t unused;\n";
            }
        } else {
            body = "    uint32_t tag;\n";
            std::string u;
            for (const hir::AdtVariant& v : a.variants) {
                std::string fields;
                for (std::size_t i = 0; i < v.payload.size(); ++i) {
                    const hir::TypeId pt = instance_type(v.payload[i], t);
                    if (!unit(pt)) {
                        fields += ctype(pt) + " _" + std::to_string(i) + "; ";
                    }
                }
                if (!fields.empty()) {
                    u += "        struct { " + fields + "} " + member(v.name) + ";\n";
                }
            }
            if (!u.empty()) {
                body += "    union {\n" + u + "    } as;\n";
            }
        }
        adt_typedef(t, n, a, body);
        return n;
    }

    // The typedef, with @packed and @align(N) as attributes, and for a @repr(C) type the check
    // that Keel's layout is the C compiler's (keel-layout(7)).
    void adt_typedef(hir::TypeId t, const std::string& n, const hir::Adt& a,
                     const std::string& body) {
        std::string attrs;
        if (a.packed) {
            attrs += "packed";
        }
        if (a.align > 1) { // @align(1) changes nothing, and gcc would count it as explicit
            attrs += (attrs.empty() ? "" : ", ") + std::string("aligned(") +
                     std::to_string(a.align) + ")";
        }
        typedefs_ += "typedef struct " +
                     (attrs.empty() ? std::string() : "__attribute__((" + attrs + ")) ") + n +
                     " {\n" + body + "} " + n + ";\n";
        if (const auto l = a.repr_c ? hir::layout(*m_, t) : std::nullopt) {
            // keel-layout(7): every build checks Keel's layout against the C compiler's
            typedefs_ += "_Static_assert(sizeof(" + n + ") == " + std::to_string(l->size) +
                         " && _Alignof(" + n + ") == " + std::to_string(l->align) +
                         ", \"keel-layout(7): Keel and the C compiler disagree on the layout of " +
                         std::string(names_->str(a.name)) + "\");\n";
        }
    }

    // `a == b` of an enum (structs are not comparable, T0001): the tags, then the variant's
    // payload, element by element, through one `static inline` function per instance.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string equality(hir::TypeId t) {
        const std::string c = ctype(t);
        const std::string n = "keel_eq_" + c.substr(5); // keel_eq_<package>_<type>
        if (!defined_.insert(n).second) {
            return n;
        }
        const hir::Adt& a = adt(ty(t).def);
        std::string cases;
        for (std::size_t k = 0; k < a.variants.size(); ++k) {
            const hir::AdtVariant& v = a.variants[k];
            std::string all;
            for (std::size_t i = 0; i < v.payload.size(); ++i) {
                const hir::TypeId pt = instance_type(v.payload[i], t);
                if (unit(pt)) {
                    continue;
                }
                const std::string m = ".as." + member(v.name) + "._" + std::to_string(i);
                all += (all.empty() ? "" : " && ") + equal("a" + m, "b" + m, pt);
            }
            if (!all.empty()) {
                cases += "    case " + std::to_string(k) + "u:\n        return " + all + ";\n";
            }
        }
        std::string f = "static inline bool " + n + "(" + c + " a, " + c + " b) {\n";
        if (cases.empty()) {
            f += "    return a.tag == b.tag;\n}\n";
        } else {
            f += "    if (a.tag != b.tag) {\n        return false;\n    }\n    switch (a.tag) {\n" +
                 cases + "    default:\n        return true;\n    }\n}\n";
        }
        equalities_ += f; // after the functions it calls: they were made above
        return n;
    }

    // `x == y` of type `t`, as C.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string equal(const std::string& x, const std::string& y, hir::TypeId t) {
        const hir::Type& tt = ty(t);
        if (tt.kind == hir::TypeKind::Refined) {
            return equal(x, y, tt.params[0]);
        }
        if (tt.kind == hir::TypeKind::Adt) {
            return equality(t) + "(" + x + ", " + y + ")";
        }
        if (tt.kind != hir::TypeKind::Int && tt.kind != hir::TypeKind::Bool) {
            problems_.push_back("no C equality for " + m_->types.name(t));
        }
        return "(" + x + " == " + y + ")";
    }

    [[nodiscard]] bool unit(hir::TypeId t) const {
        const hir::TypeKind k = ty(t).kind;
        return k == hir::TypeKind::Unit || k == hir::TypeKind::Never;
    }

    std::string signature(const hir::Function& f) {
        std::string s = ctype(f.ret) + " " + mangled(f) + "(";
        if (f.params.empty()) {
            s += "void";
        }
        for (std::size_t i = 0; i < f.params.size(); ++i) {
            s += (i == 0 ? "" : ", ") + ctype((*m_)[f.params[i]].type) + " " + local(f.params[i]);
        }
        return s + ")";
    }

    // keel-trusted(7) INLINE ASSEMBLY, as GNU extended asm: `__asm__ volatile`, never removed or
    // reordered with another. Each operand gets a local (a register variable when it names its
    // register): GNU numbers outputs before inputs, so `{n}` becomes the GNU number of operand
    // n, and every other `%` becomes `%%`. Outputs are copied to their places afterwards.
    struct AsmParts {
        std::vector<std::string> outs, ins, clobbers;
        std::vector<std::size_t> gnu; // by Keel operand number: its place among outs or ins
        std::vector<bool> is_out;
        std::vector<std::pair<std::string, std::string>> writes; // place = local, after
        std::vector<std::string> regs; // register variables, declared last: nothing between
                                       // them and the asm may call a function (GCC's rule)
    };

    // NOLINTNEXTLINE(misc-no-recursion)
    void asm_stmt(const hir::Expr& e) {
        AsmParts a;
        std::size_t k = 0;
        for (const hir::AsmOperand& op : e.asm_ops) {
            if (op.dir == ast::AsmDir::Clobber) {
                a.clobbers.push_back(c_string(op.reg));
            } else {
                asm_operand(op, *e.kids[k++], a);
            }
        }
        for (const std::string& r : a.regs) {
            put(r);
        }
        std::string line = "__asm__ volatile(" + c_string(asm_template(e, a));
        line += " : " + join(a.outs);
        line += " : " + join(a.ins);
        if (!a.clobbers.empty()) {
            line += " : " + join(a.clobbers);
        }
        put(line + ");");
        for (const auto& [place, t] : a.writes) {
            std::string copy = place;
            copy += " = ";
            copy += t;
            copy += ";";
            put(copy);
        }
    }

    static std::string join(const std::vector<std::string>& xs) {
        std::string out;
        for (const std::string& x : xs) {
            out += (out.empty() ? "" : ", ") + x;
        }
        return out;
    }

    // One operand: its value or place now, its local (or register variable, declared later),
    // and its constraint.
    // NOLINTNEXTLINE(misc-no-recursion)
    void asm_operand(const hir::AsmOperand& op, const hir::Expr& v, AsmParts& a) {
        const bool in = op.dir == ast::AsmDir::In;
        const std::string t = "k_asm" + std::to_string(temps_++);
        const std::string ct = ctype(v.type);
        std::string init; // what t starts as: an in's value, an inout's place
        std::string place;
        if (in && op.reg.empty()) {
            put(ct + " " + t + " = " + value(v, v.type) + ";");
        } else if (in) {
            init = "k_asm" + std::to_string(temps_++);
            put(ct + " " + init + " = " + value(v, v.type) + ";");
        } else {
            place = expr(v);
            init = op.dir == ast::AsmDir::InOut ? place : std::string();
        }
        std::string decl = ct + " " + t;
        if (!op.reg.empty()) {
            decl = "register " + decl + " __asm__(" + c_string(op.reg) + ")";
        }
        if (!init.empty()) {
            decl += " = " + init;
        }
        decl += ";";
        if (!op.reg.empty()) {
            a.regs.push_back(decl);
        } else if (!in) {
            put(decl);
        }
        a.gnu.push_back(in ? a.ins.size() : a.outs.size());
        a.is_out.push_back(!in);
        if (in) {
            a.ins.push_back("\"r\"(" + t + ")");
            return;
        }
        a.outs.push_back(std::string(op.dir == ast::AsmDir::InOut ? "\"+r\"(" : "\"=r\"(") + t +
                         ")");
        a.writes.emplace_back(place, t);
    }

    // The template for GNU: `{n}` as `%` and operand n's GNU number, every other `%` doubled.
    std::string asm_template(const hir::Expr& e, AsmParts& a) {
        for (std::size_t i = 0; i < a.gnu.size(); ++i) {
            a.gnu[i] += a.is_out[i] ? 0 : a.outs.size(); // inputs come after the outputs
        }
        std::vector<hir::AsmPiece> pieces;
        if (hir::split_asm(hir::string_bytes(names_->str(e.text)), a.gnu.size(), pieces)) {
            problems_.emplace_back("a malformed asm template reached the backend");
        }
        std::string tmpl;
        for (const hir::AsmPiece& p : pieces) {
            if (p.operand >= 0) {
                tmpl += "%" + std::to_string(a.gnu[static_cast<std::size_t>(p.operand)]);
                continue;
            }
            for (const char c : p.text) {
                tmpl += c == '%' ? std::string("%%") : std::string(1, c);
            }
        }
        return tmpl;
    }

    // `@export("name")`'s C signature: the function's, under the name C calls.
    std::string exported(const hir::Function& f) {
        std::string s = ctype(f.ret) + " " + f.export_name + "(";
        if (f.params.empty()) {
            s += "void";
        }
        for (std::size_t i = 0; i < f.params.size(); ++i) {
            s += (i == 0 ? "" : ", ") + ctype((*m_)[f.params[i]].type) + " " + local(f.params[i]);
        }
        return s + ")";
    }

    // The symbol C calls (keel-trusted(7) EXTERN C): it checks each `requires`, which nothing
    // proved of C's call, then calls the function. Keel's own calls skip it.
    void export_wrapper(const hir::Function& f) {
        put(exported(f) + " {");
        ++indent_;
        const std::string what = "requires of " + f.export_name + " broken by its C caller";
        for (const hir::Expr* c : f.entry_checks) {
            trap_if("!(" + expr(*c) + ")", what, c->span);
        }
        std::string call = mangled(f) + "(";
        for (std::size_t i = 0; i < f.params.size(); ++i) {
            call += (i == 0 ? "" : ", ") + local(f.params[i]);
        }
        call += ")";
        put(unit(f.ret) ? call + ";" : "return " + call + ";");
        --indent_;
        put("}");
        out_ += "\n";
    }

    // ---- Output

    void put(const std::string& text) {
        out_ += std::string(static_cast<std::size_t>(indent_) * 4, ' ') + text + "\n";
    }

    // `#line` before a statement on a new source line, so a debugger shows the .kl source.
    void line(Span span) {
        if (!span.file.valid()) {
            return;
        }
        const auto at = sources_->line_col(span.file, span.lo);
        if (at.line == last_line_) {
            return;
        }
        last_line_ = at.line;
        std::string path;
        for (const char c : sources_->path(span.file)) { // the module's own file (KEEL-025)
            if (c == '"' || c == '\\') {
                path += '\\';
            }
            path += c;
        }
        out_ += "#line " + std::to_string(at.line) + " \"" + path + "\"\n";
    }

    std::string temp(hir::TypeId t) {
        const std::string n = "tmp_" + std::to_string(temps_++);
        put(ctype(t) + " " + n + " = {0};");
        return n;
    }

    // ---- Functions

    void function(const hir::Function& f) {
        last_line_ = 0;
        ret_ = f.ret;
        line(f.span);
        put(fn_attrs(f) + linkage(f) + signature(f) + " {");
        ++indent_;
        if (f.naked) { // keel-layout(7) @naked: its asm and nothing else
            naked_body(f);
            --indent_;
            put("}");
            out_ += "\n";
            return;
        }
        for (const hir::LocalId p : f.params) {
            put("(void)" + local(p) + ";"); // an unused parameter is not a warning
        }
        if (f.body != nullptr) {
            body(*f.body, f.ret);
        } else if (f.trusted) {
            builtin(f);
        }
        --indent_;
        put("}");
        out_ += "\n";
    }

    // keel-layout(7): every @repr(C) type's typedef, and so its layout check, even unused; and
    // the consts placed in memory.
    std::string layout_prelude() {
        for (std::uint32_t i = 0; i < m_->types.size(); ++i) {
            const hir::TypeId t(i);
            const hir::Type& x = m_->types[t];
            if (x.kind == hir::TypeKind::Adt && x.params.empty()) {
                if (const auto a = m_->adts.find(x.def); a != m_->adts.end() && a->second.repr_c) {
                    (void)ctype(t);
                }
            }
        }
        std::string stored;
        for (const hir::Const& c : m_->consts) {
            if (!c.is_assert && c.value != nullptr && (!c.section.empty() || c.align != 0)) {
                stored += stored_const(c);
            }
        }
        return stored;
    }

    // keel-build(1) TARGETS: what a freestanding program cannot use, for the driver's C0003.
    void hosted_only(const std::string& what, std::optional<Span> at) {
        for (const auto& [w, s] : hosted_only_) {
            if (w == what) {
                return; // each kind once
            }
        }
        hosted_only_.emplace_back(what, at);
    }

    // keel-build(1) TARGETS: the first of the program's own locals (a parameter, a `let`, a
    // temporary) whose type holds a Vec or a Box, which a freestanding program has no heap for.
    void heap_uses() {
        std::set<FileId> files; // the program's own files: std's code is not its use
        for (const hir::Function& f : m_->functions) {
            if (f.module >= m_->modules.size() || !m_->modules[f.module].starts_with("std")) {
                files.insert(f.span.file);
            }
        }
        for (const hir::Local& l : m_->locals) {
            std::set<hir::TypeId> seen;
            if (l.mode == hir::Mode::Exec && files.contains(l.span.file)) {
                if (const std::optional<std::string> b = allocating(l.type, seen)) {
                    hosted_only("`" + *b + "`", l.span);
                }
            }
        }
    }

    // The builtin buffer type `t` holds, through type arguments, fields and payloads, if any.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::optional<std::string> allocating(hir::TypeId t, std::set<hir::TypeId>& seen) {
        if (!seen.insert(t).second) {
            return std::nullopt;
        }
        const hir::Type& x = ty(t);
        std::vector<hir::TypeId> inner = x.params;
        if (x.kind == hir::TypeKind::Adt) {
            const hir::Adt& a = adt(x.def);
            if (a.builtin == hir::Builtin::Vec || a.builtin == hir::Builtin::Box) {
                return std::string(names_->str(a.name));
            }
            for (const hir::AdtField& f : a.fields) {
                inner.push_back(f.type);
            }
            for (const hir::AdtVariant& v : a.variants) {
                inner.insert(inner.end(), v.payload.begin(), v.payload.end());
            }
        }
        for (const hir::TypeId i : inner) {
            if (std::optional<std::string> b = allocating(i, seen)) {
                return b;
            }
        }
        return std::nullopt;
    }

    // The freestanding runtime's keel_panic_hook: the program's @panic_handler, or nothing.
    std::string panic_hook() {
        std::string body = "    (void)msg;\n    (void)at;\n";
        for (const hir::Function& f : m_->functions) {
            if (f.panic_handler) {
                body = "    " + mangled(f) + "(msg, at);\n";
                break;
            }
        }
        return "void keel_panic_hook(keel_str msg, keel_str at) {\n" + body + "}\n";
    }

    // KEEL-061: `KEEL_FN` (keel_rt.h), static, for a function only the program's own C calls,
    // so the C compiler inlines and specializes it as a hand-written static one. A naked or
    // `@section` function keeps external linkage: a linker script or assembly may place or call
    // it by its symbol (keel-layout(7)).
    [[nodiscard]] static std::string linkage(const hir::Function& f) {
        return f.naked || !f.section.empty() ? std::string() : std::string("KEEL_FN ");
    }

    // keel-layout(7): `@section` and `@naked` as GNU attributes, before the signature.
    [[nodiscard]] static std::string fn_attrs(const hir::Function& f) {
        std::string a;
        if (f.naked) {
            a += "naked";
        }
        if (!f.section.empty()) {
            a += (a.empty() ? "" : ", ") + std::string("section(") + c_string(f.section) + ")";
        }
        return a.empty() ? std::string() : "__attribute__((" + a + ")) ";
    }

    // A naked function's asm, as basic asm: no operands, so the template is passed as written.
    void naked_body(const hir::Function& f) {
        if (f.body == nullptr) {
            return;
        }
        std::vector<const hir::Expr*> asms;
        for (const hir::Stmt* st : f.body->stmts) {
            if (st->kind == hir::StmtKind::Expr && st->value != nullptr &&
                st->value->kind == hir::ExprKind::Asm) {
                asms.push_back(st->value);
            }
        }
        if (!f.body->kids.empty() && f.body->kids[0]->kind == hir::ExprKind::Asm) {
            asms.push_back(f.body->kids[0]);
        }
        for (const hir::Expr* a : asms) {
            put("__asm__ volatile(" + c_string(hir::string_bytes(names_->str(a->text))) + ");");
        }
    }

    // A const placed in memory (keel-layout(7) @section, @align): a static object kept in the
    // binary, initialised by a C constant expression. Keel code still uses its value inline.
    std::string stored_const(const hir::Const& c) {
        std::string a = "used";
        if (!c.section.empty()) {
            a += ", section(" + c_string(c.section) + ")";
        }
        if (c.align != 0) {
            a += ", aligned(" + std::to_string(c.align) + ")";
        }
        return "static const " + ctype(c.type) + " keel_const_" +
               c_identifier(names_->str(c.name)) + "_" + std::to_string(c.def.raw()) +
               " __attribute__((" + a + ")) = " + static_init(*c.value, 0) + ";\n";
    }

    // A C constant initializer for a C-layout value: literals, arrays and @repr(C) structs and
    // enums (a struct holding the tag), and other consts by their values.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string static_init(const hir::Expr& e, int depth) {
        if (depth > 64) {
            problems_.emplace_back("a stored const nested too deeply");
            return "0";
        }
        if (e.kind == hir::ExprKind::Int) {
            return literal(e);
        }
        if (e.kind == hir::ExprKind::Bool) {
            return e.value != 0 ? "true" : "false";
        }
        if (e.kind == hir::ExprKind::Item) {
            if (const auto c = consts_.find(e.def);
                c != consts_.end() && c->second->value != nullptr) {
                return static_init(*c->second->value, depth + 1);
            }
        }
        if (e.kind == hir::ExprKind::Variant) {
            return "{" + std::to_string(e.value) + "}";
        }
        std::vector<std::string> parts;
        if (e.kind == hir::ExprKind::Repeat) {
            const std::string one = static_init(*e.kids[0], depth + 1);
            parts.assign(ty(e.type).len, one);
        } else if (e.kind == hir::ExprKind::Array || e.kind == hir::ExprKind::StructLit) {
            for (const hir::Expr* k : e.kids) {
                parts.push_back(static_init(*k, depth + 1));
            }
        } else {
            problems_.emplace_back("a stored const whose value is not a C constant");
            return "0";
        }
        const std::string list = "{" + join(parts) + "}";
        return e.kind == hir::ExprKind::StructLit ? list : "{" + list + "}"; // an array's struct
    }

    // A function body: its statements, then its value returned.
    void body(const hir::Expr& b, hir::TypeId ret) {
        if (b.kind != hir::ExprKind::Block) {
            line(b.span);
            finish(value(b, ret), ret);
            return;
        }
        for (const hir::Stmt* s : b.stmts) {
            stmt(*s);
        }
        if (!b.kids.empty()) {
            line(b.kids[0]->span);
            finish(value(*b.kids[0], ret), ret);
        }
    }

    void finish(const std::string& v, hir::TypeId ret) {
        if (unit(ret)) {
            discard(v);
        } else if (!v.empty()) { // empty: a call that never returns (panic) ends the body
            put("return " + v + ";");
        }
    }

    void discard(const std::string& v) {
        if (!v.empty()) {
            put("(void)(" + v + ");");
        }
    }

    // ---- Statements

    // NOLINTNEXTLINE(misc-no-recursion)
    void stmt(const hir::Stmt& s) {
        line(s.span);
        switch (s.kind) {
        case hir::StmtKind::Let: {
            const hir::Local& l = (*m_)[s.local];
            const std::string v = value(*s.value, l.type);
            if (unit(l.type)) {
                discard(v);
                return;
            }
            put(ctype(l.type) + " " + local(s.local) + " = " + v + ";");
            put("(void)" + local(s.local) + ";");
            return;
        }
        case hir::StmtKind::Assign: {
            // The place first, once: `a[f()] += 1` calls f once, and the value's left kid (this
            // same node, for `op=`) reads what was computed.
            const std::string place = expr(*s.place);
            places_[s.place] = place;
            const std::string v = value(*s.value, s.place->type);
            places_.erase(s.place);
            put(place + " = " + v + ";");
            return;
        }
        case hir::StmtKind::Expr:
            discard(expr(*s.value));
            return;
        case hir::StmtKind::Return:
            if (s.value == nullptr) {
                put("return;");
                return;
            }
            if (unit(s.value->type)) {
                discard(expr(*s.value));
                put("return;");
            } else {
                put("return " + value(*s.value, ret_) + ";");
            }
            return;
        case hir::StmtKind::Assume:
            problems_.emplace_back("an assume reached the backend: erasure did not run");
            return;
        case hir::StmtKind::Assert:
            if (!opts_->paranoid || s.value == nullptr) {
                problems_.emplace_back("an assert reached the backend: erasure did not run");
                return;
            }
            trap_if("!(" + expr(*s.value) + ")", "assertion failed", s.span); // kept: --paranoid
            return;
        case hir::StmtKind::While:
            loop(s);
            return;
        case hir::StmtKind::Break:
            put("break;");
            return;
        case hir::StmtKind::Continue:
            if (loops_.empty()) {
                problems_.emplace_back("`continue` outside a loop");
                return;
            }
            if (const hir::Stmt* step = loops_.back()->step; step != nullptr) {
                stmt(*step); // a `for`'s step runs after `continue` too
            }
            put("continue;");
            return;
        case hir::StmtKind::Opaque:
            problems_.emplace_back("a statement the backend does not know (W3)");
            return;
        case hir::StmtKind::Drop: { // drop elaboration's (KEEL-073)
            const std::string run = drop_glue(s.place->type) + "(&(" + expr(*s.place) + "));";
            if (!s.local.valid()) {
                put(run);
                return;
            }
            put("if (" + local(s.local) + ") {");
            put("    " + run);
            put("}");
            return;
        }
        }
    }

    // ---- Drops (KEEL-073; keel-ownership(7) DROP, architecture 09 section 13)

    // The function that drops a value of type t in place: its `drop`, then its parts' (a struct's
    // fields in order, the current variant's payloads, an array's elements). One per type, each
    // after those it calls.
    // NOLINTNEXTLINE(misc-no-recursion): as deep as the type
    std::string drop_glue(hir::TypeId t) {
        const hir::Type& x = ty(t);
        if (x.kind == hir::TypeKind::Refined) {
            return drop_glue(x.params[0]);
        }
        const std::string n = "keel_" + module_ + "_drop_" + spelling(t);
        if (!dropped_.insert(n).second) {
            return n;
        }
        std::string body;
        if (x.kind == hir::TypeKind::Array) {
            if (hir::needs_drop(*m_, x.params[0])) {
                body += "    for (size_t i = 0; i < " + std::to_string(x.len) + "u; ++i) {\n    " +
                        drop_glue(x.params[0]) + "(&p->v[i]);\n    }\n";
            }
        } else if (x.kind == hir::TypeKind::Adt && adt(x.def).builtin != hir::Builtin::None) {
            body = buffer_drops(adt(x.def), t); // std.vec(3), std.box(3)
        } else if (x.kind == hir::TypeKind::Adt) {
            body = adt_drops(adt(x.def), t);
        }
        drops_ += "static void " + n + "(" + ctype(t) + "* p) {\n" +
                  (body.empty() ? "    (void)p;\n" : body) + "}\n";
        return n;
    }

    // ==== TRUSTED BEGIN (KEEL-074; std.alloc(3) NOTES): the C of std.vec's and std.box's
    // functions, whose contracts the prover assumes, and their drops. A test counts these lines
    // (at most 300: regress/cgen/trusted-budget.ktest). Each size is checked before it is used.

    // The Vec or Box a trusted function is about: its `self`'s, else what it returns (or that
    // inside a Result: `with_capacity`, `Box.new`).
    hir::TypeId owner_of(const hir::Function& f) {
        const auto is_buffer = [&](hir::TypeId t) {
            return ty(t).kind == hir::TypeKind::Adt && adt(ty(t).def).builtin != hir::Builtin::None;
        };
        for (const hir::LocalId p : f.params) {
            hir::TypeId t = (*m_)[p].type;
            t = ty(t).kind == hir::TypeKind::Ref ? ty(t).params[0] : t;
            if (is_buffer(t)) {
                return t;
            }
        }
        const hir::Type& r = ty(f.ret);
        return !is_buffer(f.ret) && r.kind == hir::TypeKind::Adt && !r.params.empty() ? r.params[0]
                                                                                      : f.ret;
    }

    // `Ok(x)`, `None`, `OutOfMemory`: a value of the enum t, as C.
    std::string make(hir::TypeId t, std::string_view variant, const std::string& payload = {}) {
        const hir::Adt& a = adt(ty(t).def);
        for (std::size_t i = 0; i < a.variants.size(); ++i) {
            const hir::AdtVariant& v = a.variants[i];
            if (names_->str(v.name) != variant) {
                continue;
            }
            std::string lit = ".tag = " + std::to_string(i) + "u";
            if (!payload.empty() && !v.payload.empty() && !unit(instance_type(v.payload[0], t))) {
                lit += ", .as." + member(v.name) + " = {._0 = " + payload + "}";
            }
            return "((" + ctype(t) + "){" + lit + "})";
        }
        problems_.push_back("no variant `" + std::string(variant) + "` in " + m_->types.name(t));
        return "0";
    }

    void builtin(const hir::Function& f) {
        if (f.module < m_->modules.size() && m_->modules[f.module] == "std.slice") {
            slice_builtin(f); // std.slice(3) `swap` (KEEL-092)
            return;
        }
        if (f.module < m_->modules.size() && m_->modules[f.module] == "std.mmio") {
            mmio_builtin(f); // std.mmio(3) `read`, `write`, `at` (KEEL-085)
            return;
        }
        if (f.module < m_->modules.size() && m_->modules[f.module] == "std.str") {
            str_builtin(f); // std.str(3) `bytes` and `unchecked` (KEEL-093)
            return;
        }
        const hir::TypeId owner = owner_of(f);
        const hir::TypeId elem = ty(owner).params.at(0);
        const std::string own = ctype(owner);
        const std::string e = ctype(elem);
        const std::string n(names_->str(f.name));
        std::vector<std::string> p;
        p.reserve(f.params.size());
        for (const hir::LocalId l : f.params) {
            p.push_back(local(l));
        }
        const auto drop = [&](const std::string& x) { // what goes when it is replaced or refused
            return hir::needs_drop(*m_, elem) ? drop_glue(elem) + "(&" + x + "); " : std::string();
        };
        const bool result = ty(f.ret).kind == hir::TypeKind::Adt && ty(f.ret).params.size() == 2;
        const std::string oom =
            result ? make(f.ret, "Err", make(ty(f.ret).params[1], "OutOfMemory")) : "";
        if (adt(ty(owner).def).builtin == hir::Builtin::Box) {
            if (n == "new") {
                put(e + "* p = (" + e + "*)malloc(sizeof(" + e + "));");
                put("if (p == NULL) {");
                put("    " + drop(p[1]) + "return " + oom + ";");
                put("}");
                put("*p = " + p[1] + ";");
                put("return " + make(f.ret, "Ok", "((" + own + "){p})") + ";");
            } else if (n == "get") {
                put("return " + p[0] + "->ptr;");
            } else if (n == "set") {
                put(drop("*" + p[0] + "->ptr") + "*" + p[0] + "->ptr = " + p[1] + ";");
            } else if (n == "into_inner") {
                put(e + " v = *" + p[0] + ".ptr;");
                put("free(" + p[0] + ".ptr);");
                put("return v;");
            } else {
                problems_.push_back("no trusted Box function `" + n + "`");
            }
            return;
        }
        vec_builtin(f, n, p, own, e, oom, drop);
    }

    // std.slice's trusted functions: `swap(a, i, j)` exchanges two elements of a slice of any T, a
    // bitwise move through a temporary (nothing is dropped: both values stay in the slice).
    void slice_builtin(const hir::Function& f) {
        const std::string n(names_->str(f.name));
        if (n != "swap" || f.params.size() != 3) {
            problems_.push_back("no trusted std.slice function `" + n + "`");
            return;
        }
        hir::TypeId slice = (*m_)[f.params[0]].type;
        slice = ty(slice).kind == hir::TypeKind::Ref ? ty(slice).params[0] : slice;
        const std::string e = ctype(ty(slice).params.at(0));
        const std::string a = local(f.params[0]);
        const std::string i = local(f.params[1]);
        const std::string j = local(f.params[2]);
        put(e + " t = " + a + ".ptr[" + i + "];");
        put(a + ".ptr[" + i + "] = " + a + ".ptr[" + j + "];");
        put(a + ".ptr[" + j + "] = t;");
    }

    // std.str's trusted functions: views, no copy. `bytes(s)` is a str's bytes as a `&[u8]`, and
    // `unchecked(b)` valid bytes as a str (its requires, utf8, is proven at every call).
    void str_builtin(const hir::Function& f) {
        const std::string n(names_->str(f.name));
        if ((n != "bytes" && n != "unchecked") || f.params.size() != 1) {
            problems_.push_back("no trusted std.str function `" + n + "`");
            return;
        }
        const std::string x = local(f.params[0]);
        if (n == "bytes") { // a shared slice: nothing writes through it, so const can go
            put("return ((" + slice_type(m_->types.byte()) + "){(uint8_t*)" + x + ".ptr, " + x +
                ".len});");
        } else {
            put("return ((keel_str){" + x + ".ptr, " + x + ".len});");
        }
    }

    void vec_builtin(const hir::Function& f, const std::string& n,
                     const std::vector<std::string>& p, const std::string& own,
                     const std::string& e, const std::string& oom,
                     const std::function<std::string(const std::string&)>& drop) {
        if (n == "new") {
            put("return ((" + own + "){NULL, 0, 0});");
        } else if (n == "with_capacity") {
            put("if (" + p[1] + " > SIZE_MAX / sizeof(" + e + ")) {");
            put("    return " + oom + ";");
            put("}");
            put(e + "* p = " + p[1] + " == 0 ? NULL : (" + e + "*)malloc((size_t)" + p[1] +
                " * sizeof(" + e + "));");
            put("if (" + p[1] + " != 0 && p == NULL) {");
            put("    return " + oom + ";");
            put("}");
            put("return " + make(f.ret, "Ok", "((" + own + "){p, 0, " + p[1] + "})") + ";");
        } else if (n == "len") {
            put("return " + p[0] + "->len;");
        } else if (n == "push") {
            const std::string& v = p[0];
            put("if (" + v + "->len == " + v + "->cap) {");
            put("    uint64_t cap = " + v + "->cap == 0 ? 4 : " + v + "->cap * 2;");
            put("    if (cap < " + v + "->cap || cap > SIZE_MAX / sizeof(" + e + ")) {");
            put("        " + drop(p[2]) + "return " + oom + ";");
            put("    }");
            put("    " + e + "* grown = (" + e + "*)realloc(" + v + "->ptr, (size_t)cap * sizeof(" +
                e + "));");
            put("    if (grown == NULL) {");
            put("        " + drop(p[2]) + "return " + oom + ";");
            put("    }");
            put("    " + v + "->ptr = grown;");
            put("    " + v + "->cap = cap;");
            put("}");
            put(v + "->ptr[" + v + "->len] = " + p[2] + ";");
            put(v + "->len += 1;");
            put("return " + make(f.ret, "Ok") + ";");
        } else if (n == "pop") {
            put("if (" + p[0] + "->len == 0) {");
            put("    return " + make(f.ret, "None") + ";");
            put("}");
            put(p[0] + "->len -= 1;");
            put("return " + make(f.ret, "Some", p[0] + "->ptr[" + p[0] + "->len]") + ";");
        } else if (n == "get") {
            put("return &" + p[0] + "->ptr[" + p[1] + "];");
        } else if (n == "set") {
            put(drop(p[0] + "->ptr[" + p[1] + "]") + p[0] + "->ptr[" + p[1] + "] = " + p[2] + ";");
        } else if (n == "replace") { // the old element moves out, undropped (KEEL-132)
            put(e + " old = " + p[0] + "->ptr[" + p[1] + "]; " + p[0] + "->ptr[" + p[1] +
                "] = " + p[2] + "; return old;");
        } else if (n == "as_slice") {
            put("return ((" + ctype(f.ret) + "){" + p[0] + "->ptr, " + p[0] + "->len});");
        } else {
            problems_.push_back("no trusted Vec function `" + n + "`");
        }
    }

    // A Vec's drop: its elements in order, then its buffer. A Box's: its value, then its memory.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string buffer_drops(const hir::Adt& a, hir::TypeId t) {
        const hir::TypeId elem = ty(t).params.at(0);
        std::string body;
        if (hir::needs_drop(*m_, elem)) {
            body += a.builtin == hir::Builtin::Vec
                        ? "    for (uint64_t i = 0; i < p->len; ++i) {\n        " +
                              drop_glue(elem) + "(&p->ptr[i]);\n    }\n"
                        : "    " + drop_glue(elem) + "(p->ptr);\n";
        }
        return body + "    free(p->ptr);\n";
    }
    // std.mmio(3)'s Reg: a device register; std.vec(3)'s and std.box(3)'s: a buffer it owns.
    // NOLINTNEXTLINE(misc-no-recursion)
    void builtin_type(hir::TypeId t, const std::string& n, const hir::Adt& a) {
        if (a.builtin == hir::Builtin::Reg) {
            register_type(t, n);
        } else {
            buffer_type(t, n, a);
        }
    }
    // A Vec's C struct: its buffer, length and capacity; a Box's: its pointer (KEEL-074).
    // NOLINTNEXTLINE(misc-no-recursion)
    void buffer_type(hir::TypeId t, const std::string& n, const hir::Adt& a) {
        const std::string e = ctype(ty(t).params.at(0));
        typedefs_ +=
            "typedef struct " + n + " {\n    " + e + "* ptr;\n" +
            (a.builtin == hir::Builtin::Vec ? "    uint64_t len;\n    uint64_t cap;\n" : "") +
            "} " + n + ";\n";
    }

    // ==== TRUSTED END

    // ==== DEVICE BEGIN (trusted, KEEL-085; budget: regress/cgen/mmio-budget.ktest): std.mmio(3).
    // A Reg<T> is a struct of one volatile T, so it has T's layout and every access through it is
    // one volatile access of T's width, which the C compiler keeps as written.
    // NOLINTNEXTLINE(misc-no-recursion)
    void register_type(hir::TypeId t, const std::string& n) {
        typedefs_ += "typedef struct " + n + " {\n    volatile " + ctype(ty(t).params.at(0)) +
                     " v;\n} " + n + ";\n";
    }
    // `read` loads, `write` stores, and `at` makes the address a pointer to the register block.
    void mmio_builtin(const hir::Function& f) {
        const std::string n(names_->str(f.name));
        std::vector<std::string> p;
        p.reserve(f.params.size());
        for (const hir::LocalId l : f.params) {
            p.push_back(local(l));
        }
        if (n == "read") {
            put("return " + p.at(0) + "->v;");
        } else if (n == "write") {
            put("((" + ctype(owner_of(f)) + "*)" + p.at(0) + ")->v = " + p.at(1) + ";");
        } else if (n == "at") {
            put("return (" + ctype(f.ret) + ")(uintptr_t)" + p.at(0) + ";");
        } else {
            problems_.push_back("no trusted std.mmio function `" + n + "`");
        }
    }
    // ==== DEVICE END

    // A part's drop, if it needs one: `    keel_m_drop_N(&p->a);`.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string part_drop(hir::TypeId pt, const std::string& at) {
        return hir::needs_drop(*m_, pt) ? "    " + drop_glue(pt) + "(&" + at + ");\n" : "";
    }

    // A struct's or enum's drop: its own `drop`, then its fields, or its variant's payloads.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string adt_drops(const hir::Adt& a, hir::TypeId t) {
        std::string body;
        if (const auto f = fns_.find(a.drop); a.drop.valid() && f != fns_.end()) {
            body += "    " + mangled(*f->second) + "(p);\n";
        }
        if (!a.is_enum) {
            for (const hir::AdtField& f : a.fields) {
                body += part_drop(instance_type(f.type, t), "p->" + member(f.name));
            }
            return body;
        }
        std::string cases;
        for (std::size_t v = 0; v < a.variants.size(); ++v) {
            const hir::AdtVariant& var = a.variants[v];
            std::string payloads;
            for (std::size_t i = 0; i < var.payload.size(); ++i) {
                payloads += part_drop(instance_type(var.payload[i], t),
                                      "p->as." + member(var.name) + "._" + std::to_string(i));
            }
            if (!payloads.empty()) {
                cases +=
                    "    case " + std::to_string(v) + "u:\n    " + payloads + "        break;\n";
            }
        }
        if (!cases.empty()) {
            body += "    switch (p->tag) {\n" + cases + "    default:\n        break;\n    }\n";
        }
        return body;
    }

    // `while c { body }` (and a `for`, with its step) as
    //     for (;;) { <c's statements>; if (!(c)) break; <body>; <step> }
    // so the condition's calls run before each test, in order. The invariants and the measure were
    // erased: they were proven.
    // NOLINTNEXTLINE(misc-no-recursion)
    void loop(const hir::Stmt& s) {
        put("for (;;) {");
        ++indent_;
        const std::string c = expr(*s.value);
        put("if (!(" + c + ")) {");
        put("    break;");
        put("}");
        --indent_;
        loops_.push_back(&s);
        branch(*s.body, "", s.body->type);
        loops_.pop_back();
        if (s.step != nullptr) {
            ++indent_;
            stmt(*s.step);
            --indent_;
        }
        put("}");
    }

    // ---- Expressions

    // `e` as a value of type `to`: the only conversion is `&[T; n]` (or `&mut`) to `&[T]`.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string value(const hir::Expr& e, hir::TypeId to) {
        std::string v = expr(e);
        if (e.type == to || unit(to)) {
            return v;
        }
        const hir::Type& t = ty(to);
        const hir::Type& f = ty(e.type);
        if (t.kind == hir::TypeKind::Ref && f.kind == hir::TypeKind::Ref &&
            ty(t.params[0]).kind == hir::TypeKind::Slice &&
            ty(f.params[0]).kind == hir::TypeKind::Array) {
            const hir::Type& a = ty(f.params[0]);
            return "((" + ctype(to) + "){(" + v + ")->v, UINT64_C(" + std::to_string(a.len) + ")})";
        }
        return v; // the same C type: &mut [T] as &[T], `never` as anything
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    std::string expr(const hir::Expr& e) {
        if (const auto p = places_.find(&e); p != places_.end()) {
            return p->second; // `place op= v`: the place, already evaluated
        }
        switch (e.kind) {
        case hir::ExprKind::Int:
            return literal(e);
        case hir::ExprKind::Bool:
            return e.value != 0 ? "true" : "false";
        case hir::ExprKind::Str:
            return "KEEL_STR(" + c_string(hir::string_bytes(names_->str(e.text))) + ")";
        case hir::ExprKind::Local:
            return local(e.local);
        case hir::ExprKind::Item:
            return item(e);
        case hir::ExprKind::Builtin:
            if (opts_->freestanding) { // keel-build(1) TARGETS: no output to print to
                hosted_only("`std.io`", e.span);
            }
            return "keel_std_io_" + c_identifier(names_->str(e.text));
        case hir::ExprKind::Unary:
            return unary(e);
        case hir::ExprKind::Binary:
            return binary(e);
        case hir::ExprKind::Cast: {
            const std::string x = expr(*e.kids[0]);
            const bool from_ptr = ty(e.kids[0]->type).kind == hir::TypeKind::Ptr;
            const bool to_ptr = ty(e.type).kind == hir::TypeKind::Ptr;
            if (from_ptr || to_ptr) { // keel-trusted(7): addresses go through uintptr_t
                const bool address = ty(e.kids[0]->type).kind == hir::TypeKind::Int ||
                                     ty(e.type).kind == hir::TypeKind::Int;
                return "((" + ctype(e.type) + ")" + (address ? "(uintptr_t)" : "") + "(" + x + "))";
            }
            if (opts_->paranoid) {
                cast_check(x, e.kids[0]->type, e);
            }
            return "((" + ctype(e.type) + ")(" + x + "))";
        }
        case hir::ExprKind::Call:
            return call(e);
        case hir::ExprKind::If:
            return if_expr(e);
        case hir::ExprKind::Block:
            return block(e);
        case hir::ExprKind::Asm:
            asm_stmt(e);
            return "((void)0)";
        case hir::ExprKind::Result:
        case hir::ExprKind::Old:
            problems_.emplace_back("a contract expression reached the backend");
            return "0";
        case hir::ExprKind::Index:
            return index(e);
        case hir::ExprKind::Array:
            return array(e);
        case hir::ExprKind::Repeat:
            return repeat(e);
        case hir::ExprKind::Len: {
            const auto [base, t] = sequence(*e.kids[0]);
            if (ty(t).kind == hir::TypeKind::Array) {
                return "UINT64_C(" + std::to_string(ty(t).len) + ")";
            }
            return "((uint64_t)" + base + ".len)";
        }
        case hir::ExprKind::Quant:
            problems_.emplace_back("a quantifier reached the backend");
            return "0";
        case hir::ExprKind::StructLit:
            return struct_literal(e);
        case hir::ExprKind::Field:
            return field(e);
        case hir::ExprKind::Variant:
            return variant(e);
        case hir::ExprKind::Match:
            return match(e);
        case hir::ExprKind::SpecOp:
            problems_.emplace_back("a seq, set or map operation reached the backend");
            return "0";
        case hir::ExprKind::Opaque:
            problems_.emplace_back("a construct the backend does not know (W3)");
            return "0";
        case hir::ExprKind::Temp: { // a temporary that is dropped later: it has a name (KEEL-073)
            const std::string v = value(*e.kids[0], e.type);
            put(ctype(e.type) + " " + local(e.local) + " = " + v + ";");
            return local(e.local);
        }
        }
        return "0";
    }

    // An integer literal of its type. INTn_MIN cannot be written as `-` of a literal.
    std::string literal(const hir::Expr& e) {
        const std::string t = ctype(e.type);
        constexpr std::uint64_t kSmall = 2147483647; // fits `int`: no suffix needed
        if (!e.negative) {
            if (e.value <= kSmall) {
                return "((" + t + ")" + std::to_string(e.value) + ")";
            }
            return "((" + t + ")UINT64_C(" + std::to_string(e.value) + "))";
        }
        if (e.value == (std::uint64_t{1} << 63)) {
            return "((" + t + ")INT64_MIN)";
        }
        return "((" + t + ")-INT64_C(" + std::to_string(e.value) + "))";
    }

    // NOLINTNEXTLINE(misc-no-recursion): a const's value is an expression
    std::string item(const hir::Expr& e) {
        if (const auto f = fns_.find(e.def); f != fns_.end()) {
            return mangled(*f->second);
        }
        if (const auto c = consts_.find(e.def); c != consts_.end() && c->second->value != nullptr) {
            return "(" + expr(*c->second->value) + ")"; // a const is its (pure) value
        }
        // the built-ins (keel-functions(7) BUILT-INS) that compiled code may call
        const std::string_view name = e.text.valid() ? names_->str(e.text) : "";
        if (name == "panic") {
            return "keel_panic_str";
        }
        if (name == "unreachable") {
            return "keel_unreachable";
        }
        problems_.emplace_back("an item the backend does not know");
        return "0";
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::string unary(const hir::Expr& e) {
        std::string x = expr(*e.kids[0]);
        const std::string t = ctype(e.type);
        if (e.unop == ast::UnOp::Neg) {
            if (opts_->paranoid) {
                return checked("sub", "0", x, e);
            }
            return "((" + t + ")(-" + x + "))"; // proven to fit (V0003)
        }
        if (e.unop == ast::UnOp::Not) {
            if (ty(e.type).kind == hir::TypeKind::Bool) {
                return "(!" + x + ")";
            }
            return "((" + t + ")(~" + x + "))";
        }
        const hir::Expr& k = *e.kids[0];
        if (e.unop == ast::UnOp::Deref) {
            return ty(k.type).kind == hir::TypeKind::Ref &&
                           ty(ty(k.type).params[0]).kind == hir::TypeKind::Slice
                       ? x // `*s` of a slice reference is the slice: still the fat pointer
                       : "(*" + x + ")";
        }
        // & and &mut. A slicing `&a[i..j]` is already a fat pointer.
        if (ty(k.type).kind == hir::TypeKind::Slice) {
            return x;
        }
        // A place, or a named temporary already (`[x; n]` fills one): its address is fine.
        const bool place = k.kind == hir::ExprKind::Local || k.kind == hir::ExprKind::Index ||
                           k.kind == hir::ExprKind::Repeat || k.kind == hir::ExprKind::Field ||
                           (k.kind == hir::ExprKind::Unary && k.unop == ast::UnOp::Deref);
        if (place) {
            return "(&" + x + ")";
        }
        const std::string tmp = "tmp_" + std::to_string(temps_++); // `&[1, 2]`: a named temporary
        put(ctype(k.type) + " " + tmp + " = " + x + ";");
        return "(&" + tmp + ")";
    }

    // What an Index or Len reads from: `base` behind as many `*` as `e` has references, with its
    // type. A slice reference is not dereferenced: the fat pointer is the slice.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::pair<std::string, hir::TypeId> sequence(const hir::Expr& e) {
        std::string base = expr(e);
        hir::TypeId t = e.type;
        while (ty(t).kind == hir::TypeKind::Ref) {
            const hir::TypeId to = ty(t).params[0];
            if (ty(to).kind == hir::TypeKind::Slice) {
                return {base, to};
            }
            base.insert(0, "(*");
            base += ")";
            t = to;
        }
        return {base, t};
    }

    // `a[i]`, proven in bounds (V0004), and the slicing `a[i..j]` / `a[i..=j]`, a fat pointer.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string index(const hir::Expr& e) {
        const auto [base, t] = sequence(*e.kids[0]);
        const hir::Expr& i = *e.kids[1];
        const bool is_array = ty(t).kind == hir::TypeKind::Array;
        const std::string elems = base + (is_array ? ".v" : ".ptr");
        const bool is_str = ty(t).kind == hir::TypeKind::Str;
        const std::string len =
            is_array ? "UINT64_C(" + std::to_string(ty(t).len) + ")" : "(uint64_t)" + base + ".len";
        if (ty(i.type).kind != hir::TypeKind::Range) {
            const std::string k = expr(i);
            if (opts_->paranoid) {
                index_check(k, len, e);
            }
            return elems + "[" + k + "]";
        }
        if (i.kind != hir::ExprKind::Binary) {
            problems_.emplace_back("a slicing whose range is not written `i..j`");
            return "0";
        }
        const std::string lo = expr(*i.kids[0]);
        std::string hi = expr(*i.kids[1]);
        if (opts_->paranoid) {
            slice_check(lo, hi, i.binop == ast::BinOp::RangeIncl, len, e);
        }
        if (i.binop == ast::BinOp::RangeIncl) {
            hi = "(" + hi + " + 1)";
        }
        if (opts_->paranoid && is_str) { // V0016: both ends at character boundaries (KEEL-093)
            const auto inside = [&](const std::string& k) {
                return "((uint64_t)(" + k + ") < " + len + " && (" + elems + "[" + k +
                       "] & 0xC0) == 0x80)";
            };
            trap_if(inside(lo) + " || " + inside(hi), "string slice inside a character", e.span);
        }
        const std::string type = is_str ? "keel_str" : slice_type(ty(t).params[0]);
        return "((" + type + "){" + elems + " + " + lo + ", " + hi + " - " + lo + "})";
    }

    // `[a, b, c]`: a compound literal of the array struct. No element needs converting: an array
    // cannot hold references (second-class, keel-ownership(7)).
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string array(const hir::Expr& e) {
        std::string items;
        for (const hir::Expr* k : e.kids) {
            items += (items.empty() ? "" : ", ") + expr(*k);
        }
        return "((" + ctype(e.type) + "){{" + (items.empty() ? "0" : items) + "}})";
    }

    // `[x; n]`: x evaluated once, then copied into each element.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string repeat(const hir::Expr& e) {
        const std::string x = expr(*e.kids[0]);
        const std::string t = temp(e.type);
        const std::string k = "k_" + std::to_string(temps_++);
        put("for (uint64_t " + k + " = 0; " + k + " < UINT64_C(" + std::to_string(ty(e.type).len) +
            "); ++" + k + ") {");
        put("    " + t + ".v[" + k + "] = " + x + ";");
        put("}");
        return t;
    }

    // ---- keel test (KEEL-060; keel-test(1))

    // The program of `keel test`: the tests whose names contain the filter, by name and function,
    // for keel_test_main in the runtime, which runs each and reports.
    std::string test_harness() {
        std::vector<std::pair<std::string, std::string>> run; // name, C function
        std::size_t filtered = 0;
        for (const hir::Function& f : m_->functions) {
            if (!f.is_test()) {
                continue;
            }
            std::string shown = hir::string_bytes(names_->str(f.test_name));
            if (shown.find(*opts_->tests) == std::string::npos) {
                ++filtered;
                continue;
            }
            run.emplace_back(std::move(shown), mangled(f));
        }
        std::string c = "\n";
        std::string names = "(const char* const*)0";
        std::string fns = "(void (*const*)(void))0";
        if (!run.empty()) {
            c += "static const char* const keel_test_names[] = {\n";
            for (const auto& [n, fn] : run) {
                c += "    " + c_string(n) + ",\n";
            }
            c += "};\nstatic void (*const keel_test_fns[])(void) = {\n";
            for (const auto& [n, fn] : run) {
                c += "    " + fn + ",\n";
            }
            c += "};\n";
            names = "keel_test_names";
            fns = "keel_test_fns";
        }
        return c + "void keel_program_main(void) {\n    keel_test_main(" + names + ", " + fns +
               ", UINT64_C(" + std::to_string(run.size()) + "), UINT64_C(" +
               std::to_string(filtered) + "));\n}\n";
    }

    // ---- Run-time checks of --paranoid (KEEL-059; keel-build(1) PARANOID)

    // Where a check stands, for its message: `file.kl:3:9`, as a C string literal.
    [[nodiscard]] std::string where(Span span) const {
        if (!span.file.valid()) {
            return c_string("?");
        }
        const auto at = sources_->line_col(span.file, span.lo);
        return c_string(std::string(sources_->path(span.file)) + ":" + std::to_string(at.line) +
                        ":" + std::to_string(at.col));
    }

    // `if (failed) keel_trap(what, where);`
    void trap_if(const std::string& failed, std::string_view what, Span span) {
        put("if (" + bare(failed) + ") {");
        put("    keel_trap(\"" + std::string(what) + "\", " + where(span) + ");");
        put("}");
    }

    // `a op b` (+, -, *), or `0 - a` for a negation, through the compiler's overflow builtin: the
    // exact result, or a trap when it does not fit the type (V0003).
    std::string checked(std::string_view builtin, const std::string& a, const std::string& b,
                        const hir::Expr& e) {
        const std::string r = "tmp_" + std::to_string(temps_++);
        put(ctype(e.type) + " " + r + " = 0;");
        trap_if("__builtin_" + std::string(builtin) + "_overflow(" + a + ", " + b + ", &" + r + ")",
                "arithmetic overflow", e.span);
        return r;
    }

    // `/` and `%`: no zero divisor, and no signed MIN / -1 (V0009).
    void division_checks(const std::string& a, const std::string& b, const hir::Expr& e) {
        trap_if("(" + b + ") == 0", "division by zero", e.span);
        const hir::IntInfo info = hir::int_info(ty(m_->types.base(e.type)).int_kind);
        if (info.is_signed) {
            trap_if("(" + b + ") == -1 && (" + a + ") == INT" + std::to_string(info.bits) + "_MIN",
                    "division overflow", e.span);
        }
    }

    // A shift amount below the width (V0015). A negative amount is huge as uint64_t.
    void shift_check(const std::string& amount, const hir::Expr& e) {
        const hir::IntInfo info = hir::int_info(ty(m_->types.base(e.type)).int_kind);
        trap_if("(uint64_t)(" + amount + ") >= UINT64_C(" + std::to_string(info.bits) + ")",
                "shift amount too large", e.span);
    }

    // A narrowing `x as T` keeps x (V0010): only the comparisons that can fail for x's type, so
    // none is always false (-Wtype-limits).
    void cast_check(const std::string& x, hir::TypeId from, const hir::Expr& e) {
        const hir::Type& f = ty(m_->types.base(from));
        const hir::Type& t = ty(m_->types.base(e.type));
        if (f.kind != hir::TypeKind::Int || t.kind != hir::TypeKind::Int) {
            return;
        }
        const hir::IntInfo src = hir::int_info(f.int_kind);
        const hir::IntInfo dst = hir::int_info(t.int_kind);
        const unsigned src_value_bits = src.is_signed ? src.bits - 1 : src.bits; // of its max
        const unsigned dst_value_bits = dst.is_signed ? dst.bits - 1 : dst.bits;
        const std::uint64_t dst_max =
            dst_value_bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << dst_value_bits) - 1;
        std::string failed;
        if (src.is_signed && !dst.is_signed) {
            failed = "(" + x + ") < 0"; // negative: no unsigned type keeps it
        } else if (src.is_signed && src.bits > dst.bits) {
            failed = "(int64_t)(" + x + ") < -INT64_C(" + std::to_string(dst_max + 1) + ")";
        }
        if (src_value_bits > dst_value_bits) {
            // signed to signed in int64_t; otherwise x is not negative here (unsigned, or past
            // the `< 0` before it), so uint64_t holds it
            const std::string upper =
                src.is_signed && dst.is_signed
                    ? "(int64_t)(" + x + ") > INT64_C(" + std::to_string(dst_max) + ")"
                    : "(uint64_t)(" + x + ") > UINT64_C(" + std::to_string(dst_max) + ")";
            failed += (failed.empty() ? "" : " || ") + upper;
        }
        if (!failed.empty()) {
            trap_if(failed, "cast loses information", e.span);
        }
    }

    // `a[i]` has i < len (V0004). An index is a usize.
    void index_check(const std::string& i, const std::string& len, const hir::Expr& e) {
        trap_if("(uint64_t)(" + i + ") >= " + len, "index out of bounds", e.span);
    }

    // `a[lo..hi]` has lo <= hi <= len; `a[lo..=hi]` has hi < len and lo <= hi + 1 (V0004).
    void slice_check(const std::string& lo, const std::string& hi, bool inclusive,
                     const std::string& len, const hir::Expr& e) {
        const std::string l = "(uint64_t)(" + lo + ")";
        const std::string h = "(uint64_t)(" + hi + ")";
        // from 0, `0 > h` cannot hold: GCC's -Wtype-limits says so (an error under -Werror)
        const bool from_zero = lo == "((uint64_t)0)" || lo == "0";
        if (inclusive) {
            trap_if(h + " >= " + len + (from_zero ? "" : " || " + l + " > " + h + " + 1"),
                    "index out of bounds", e.span);
        } else {
            trap_if((from_zero ? "" : l + " > " + h + " || ") + h + " > " + len,
                    "index out of bounds", e.span);
        }
    }

    // ---- Structs, enums and match (KEEL-057)

    // `S { a: x, b: y }`: a compound literal, fields designated, in declaration order (the kids'
    // order: their statements already ran in source order). A unit field is evaluated, not stored.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string struct_literal(const hir::Expr& e) {
        const hir::Adt& a = adt(ty(e.type).def);
        std::string items;
        for (std::size_t i = 0; i < e.kids.size() && i < a.fields.size(); ++i) {
            const hir::TypeId ft = instance_type(a.fields[i].type, e.type);
            const std::string v = value(*e.kids[i], ft);
            if (unit(ft)) {
                discard(v);
                continue;
            }
            items += (items.empty() ? "" : ", ") + std::string(".") + member(a.fields[i].name) +
                     " = " + v;
        }
        return "((" + ctype(e.type) + "){" + (items.empty() ? "0" : items) + "})";
    }

    // `x.f`, through as many references as x has: an lvalue when x is one, so it is also a place.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string field(const hir::Expr& e) {
        auto [base, t] = sequence(*e.kids[0]);
        t = m_->types.base(t);
        const hir::Adt& a = adt(ty(t).def);
        if (unit(e.type)) {
            return "";
        }
        return "(" + base + "." + member(a.fields.at(e.value).name) + ")";
    }

    // `V(x, y)`: the tag, and the variant's payload struct.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string variant(const hir::Expr& e) {
        const hir::Adt& a = adt(ty(e.type).def);
        const hir::AdtVariant& v = a.variants.at(e.value);
        std::string items;
        for (std::size_t i = 0; i < e.kids.size() && i < v.payload.size(); ++i) {
            const hir::TypeId pt = instance_type(v.payload[i], e.type);
            const std::string x = value(*e.kids[i], pt);
            if (unit(pt)) {
                discard(x);
                continue;
            }
            items +=
                (items.empty() ? "" : ", ") + std::string("._") + std::to_string(i) + " = " + x;
        }
        std::string lit = ".tag = " + std::to_string(e.value) + "u";
        if (!items.empty()) {
            lit += ", .as." + member(v.name) + " = {" + items + "}";
        }
        return "((" + ctype(e.type) + "){" + lit + "})";
    }

    // `match` as an if-chain on a copy of the subject: each arm tests its pattern, binds, tests its
    // guard, runs its body and jumps to the end. A `goto`, not a `break` out of a wrapper loop, so
    // a `break` or `continue` in an arm still reaches the Keel loop around the match. The unguarded
    // arms are exhaustive (T0005), so a value no earlier arm took is the last arm's when that arm
    // has no guard: it is the default, untested (BUG-0070: a test per probe in std.map's find).
    // Otherwise falling past the last arm is keel_unreachable().
    // `match *r` or `match r`, r a reference, with no guards reads the subject through r, not a
    // copy: with no guard, none of the program's code runs between the first test and the last
    // binding (tests and bindings are cgen's own, and an arm binds before its body runs), so every
    // read sees what a copy would hold. The C compiler then loads a payload only in the arm that
    // binds it (BUG-0070). A guard is the program's code, run between tests: then a copy.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string match(const hir::Expr& e) {
        const hir::Expr* reference = e.kids[0];
        if (reference->kind == hir::ExprKind::Unary && reference->unop == ast::UnOp::Deref) {
            reference = reference->kids[0]; // `match *r`, as `match r`
        }
        const hir::Type& rt = ty(reference->type);
        const bool through = rt.kind == hir::TypeKind::Ref &&
                             ty(rt.params[0]).kind != hir::TypeKind::Ref &&
                             ty(rt.params[0]).kind != hir::TypeKind::Slice &&
                             std::none_of(e.arms.begin(), e.arms.end(),
                                          [](const hir::Arm& a) { return a.guard != nullptr; });
        // The subject, evaluated once before any arm: a copy of it, or the reference to it.
        auto [subject, st] =
            through ? std::pair{expr(*reference), reference->type} : sequence(*e.kids[0]);
        if (!through) {
            st = m_->types.base(st);
        }
        const bool valued = !unit(e.type);
        const std::string target = valued ? temp(e.type) : "";
        const std::string held = "tmp_" + std::to_string(temps_++);
        put(ctype(st) + " " + held + " = " + subject + ";");
        put("(void)" + held + ";");
        const std::string copy = through ? "(*" + held + ")" : held;
        st = through ? m_->types.base(rt.params[0]) : st;
        const std::string end = "keel_match_" + std::to_string(temps_++);
        const bool last_default = !e.arms.empty() && e.arms.back().guard == nullptr &&
                                  ty(st).kind != hir::TypeKind::Opaque;
        for (const hir::Arm& arm : e.arms) {
            const bool is_default = last_default && &arm == &e.arms.back();
            const std::string test = is_default ? "true" : pattern_test(*arm.pattern, copy);
            put(test == "true" ? std::string("{") : "if (" + bare(test) + ") {");
            ++indent_;
            bindings(*arm.pattern, copy);
            if (arm.guard != nullptr) {
                const std::string guard = expr(*arm.guard);
                put("if (" + bare(guard) + ") {");
                ++indent_;
            }
            --indent_; // branch indents the body itself
            branch(*arm.body, target, e.type);
            ++indent_;
            put("goto " + end + ";");
            if (arm.guard != nullptr) {
                --indent_;
                put("}");
            }
            --indent_;
            put("}");
        }
        if (!last_default) {
            put("keel_unreachable();");
        }
        if (!e.arms.empty()) {
            put(end + ":;");
        }
        return target;
    }

    // A pattern's test of `place` (a C lvalue of the pattern's type), with no side effects: "true"
    // when it always matches.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string pattern_test(const hir::Pattern& p, const std::string& place) {
        const hir::TypeId t = m_->types.base(p.type);
        switch (p.kind) {
        case hir::PatternKind::Wildcard:
        case hir::PatternKind::Binding:
            return "true";
        case hir::PatternKind::Literal:
            if (ty(t).kind == hir::TypeKind::Bool) {
                return p.value != 0 ? place : "(!" + place + ")";
            }
            return "(" + place + " == " + bound(t, p.value, p.negative) + ")";
        case hir::PatternKind::Range:
            return range_test(p, t, place);
        case hir::PatternKind::Variant:
            return variant_test(p, t, place);
        case hir::PatternKind::Struct:
            return struct_test(p, t, place);
        }
        return "true";
    }

    // `V(p0, p1)`: the tag, then each payload pattern that tests anything.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string variant_test(const hir::Pattern& p, hir::TypeId t, const std::string& place) {
        const hir::AdtVariant& v = adt(ty(t).def).variants.at(p.index);
        std::string all = "(" + place + ".tag == " + std::to_string(p.index) + "u)";
        bool more = false;
        for (std::size_t i = 0; i < p.kids.size() && i < v.payload.size(); ++i) {
            if (unit(instance_type(v.payload[i], t))) {
                continue;
            }
            const std::string sub = pattern_test(*p.kids[i], payload(place, v, i));
            if (sub != "true") {
                all += " && " + sub;
                more = true;
            }
        }
        return more ? "(" + all + ")" : all;
    }

    // `S { f: p, .. }`: each field pattern that tests anything. One pair of parentheses, around
    // two or more: `if ((a == b))` is -Wparentheses-equality in clang.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string struct_test(const hir::Pattern& p, hir::TypeId t, const std::string& place) {
        const hir::Adt& a = adt(ty(t).def);
        std::string all;
        int subs = 0;
        for (std::size_t i = 0; i < p.kids.size() && i < a.fields.size(); ++i) {
            if (unit(instance_type(a.fields[i].type, t))) {
                continue;
            }
            const std::string sub =
                pattern_test(*p.kids[i], place + "." + member(a.fields[i].name));
            if (sub != "true") {
                all += (all.empty() ? "" : " && ") + sub;
                ++subs;
            }
        }
        if (subs == 0) {
            return "true";
        }
        return subs == 1 ? all : "(" + all + ")";
    }

    [[nodiscard]] std::string payload(const std::string& place, const hir::AdtVariant& v,
                                      std::size_t i) const {
        return place + ".as." + member(v.name) + "._" + std::to_string(i);
    }

    // An integer pattern's value, as a literal of the subject's type.
    std::string bound(hir::TypeId t, std::uint64_t value, bool negative) {
        hir::Expr lit;
        lit.kind = hir::ExprKind::Int;
        lit.type = t;
        lit.value = value;
        lit.negative = negative;
        return literal(lit);
    }

    // `lo..hi` / `lo..=hi`. Compared in 64 bits, signed or not as the type, so no comparison is
    // always true for the type (-Wtype-limits); a bound at the type's own end is left out.
    std::string range_test(const hir::Pattern& p, hir::TypeId t, const std::string& place) {
        const hir::IntInfo info = hir::int_info(ty(t).int_kind);
        const std::string wide = info.is_signed ? "(int64_t)" : "(uint64_t)";
        const std::string suffix = info.is_signed ? "INT64_C(" : "UINT64_C(";
        const std::uint64_t top = std::uint64_t{1} << (info.bits - 1); // |MIN| of the signed type
        const auto number = [&](std::uint64_t v, bool neg) {
            if (neg && v == (std::uint64_t{1} << 63)) {
                return std::string("INT64_MIN");
            }
            return std::string(neg ? "-" : "") + suffix + std::to_string(v) + ")";
        };
        const bool lo_is_min = info.is_signed ? p.negative && p.value == top : p.value == 0;
        const std::uint64_t max = info.is_signed ? top - 1 : top + (top - 1);
        const bool hi_is_max = p.inclusive && !p.hi_negative && p.hi == max;
        std::string all;
        if (!lo_is_min) {
            all = "(" + wide + place + " >= " + number(p.value, p.negative) + ")";
        }
        if (!hi_is_max) {
            all += (all.empty() ? "" : " && ") + std::string("(") + wide + place +
                   (p.inclusive ? " <= " : " < ") + number(p.hi, p.hi_negative) + ")";
        }
        if (all.empty()) {
            return "true";
        }
        return lo_is_min || hi_is_max ? all : "(" + all + ")"; // one bound: already one pair
    }

    // The locals a pattern binds, copied out of `place`.
    // NOLINTNEXTLINE(misc-no-recursion)
    void bindings(const hir::Pattern& p, const std::string& place) {
        const hir::TypeId t = m_->types.base(p.type);
        switch (p.kind) {
        case hir::PatternKind::Binding: {
            const hir::TypeId lt = (*m_)[p.local].type;
            if (!unit(lt)) {
                put(ctype(lt) + " " + local(p.local) + " = " + place + ";");
                put("(void)" + local(p.local) + ";");
            }
            return;
        }
        case hir::PatternKind::Variant: {
            const hir::AdtVariant& v = adt(ty(t).def).variants.at(p.index);
            for (std::size_t i = 0; i < p.kids.size() && i < v.payload.size(); ++i) {
                if (!unit(instance_type(v.payload[i], t))) {
                    bindings(*p.kids[i], payload(place, v, i));
                }
            }
            return;
        }
        case hir::PatternKind::Struct: {
            const hir::Adt& a = adt(ty(t).def);
            for (std::size_t i = 0; i < p.kids.size() && i < a.fields.size(); ++i) {
                if (!unit(instance_type(a.fields[i].type, t))) {
                    bindings(*p.kids[i], place + "." + member(a.fields[i].name));
                }
            }
            return;
        }
        case hir::PatternKind::Wildcard:
        case hir::PatternKind::Literal:
        case hir::PatternKind::Range:
            return;
        }
    }

    [[nodiscard]] static bool zero(const hir::Expr& e) {
        return e.kind == hir::ExprKind::Int && e.value == 0;
    }
    [[nodiscard]] bool unsigned_int(hir::TypeId t) const {
        const hir::Type& x = ty(m_->types.base(t));
        return x.kind == hir::TypeKind::Int && !hir::int_info(x.int_kind).is_signed;
    }
    // `u >= 0`, `0 <= u` (true) and `u < 0`, `0 > u` (false) for an unsigned u; nothing otherwise.
    [[nodiscard]] std::optional<bool> unsigned_zero(const hir::Expr& e) const {
        using ast::BinOp;
        const hir::Expr& l = *e.kids[0];
        const hir::Expr& r = *e.kids[1];
        if (zero(r) && unsigned_int(l.type)) {
            if (e.binop == BinOp::Ge) {
                return true;
            }
            if (e.binop == BinOp::Lt) {
                return false;
            }
        }
        if (zero(l) && unsigned_int(r.type)) {
            if (e.binop == BinOp::Le) {
                return true;
            }
            if (e.binop == BinOp::Gt) {
                return false;
            }
        }
        return std::nullopt;
    }

    // NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
    std::string binary(const hir::Expr& e) {
        using ast::BinOp;
        const BinOp op = e.binop;
        if (op == BinOp::And || op == BinOp::Or) {
            return junction(e);
        }
        const std::string a = expr(*e.kids[0]);
        const std::string b = expr(*e.kids[1]);
        const std::string t = ctype(e.type);
        const auto plain = [&](std::string_view sym) {
            return "((" + t + ")(" + a + " " + std::string(sym) + " " + b + "))";
        };
        // In unsigned 64-bit arithmetic, read back as the type: mod 2^n (rule 3).
        const auto wide = [&](std::string_view sym) {
            return "((" + t + ")((uint64_t)" + a + " " + std::string(sym) + " (uint64_t)" + b +
                   "))";
        };
        const auto compare = [&](std::string_view sym) {
            return "(" + a + " " + std::string(sym) + " " + b + ")";
        };
        // An unsigned value against 0 where the answer is fixed (`x >= 0`, `b < 0`): generic code
        // instantiated at an unsigned type writes these (std.num(3)), and C compilers warn that the
        // comparison is always true or false (-Wtype-limits). The answer, the operand still read.
        if (const auto fixed = unsigned_zero(e); fixed.has_value()) {
            const std::string& x = zero(*e.kids[0]) ? b : a;
            return "((void)(" + x + "), " + (*fixed ? "1" : "0") + ")";
        }
        if ((op == BinOp::Eq || op == BinOp::Ne) &&
            ty(m_->types.base(e.kids[0]->type)).kind == hir::TypeKind::Adt) {
            const std::string eq = equal(a, b, e.kids[0]->type); // an enum: its function
            return op == BinOp::Eq ? eq : "(!" + eq + ")";
        }
        if ((op == BinOp::Eq || op == BinOp::Ne) &&
            ty(m_->types.base(e.kids[0]->type)).kind == hir::TypeKind::Str) {
            const std::string eq = "keel_str_eq(" + a + ", " + b + ")"; // KEEL-128: the bytes
            return op == BinOp::Eq ? eq : "(!" + eq + ")";
        }
        if (op == BinOp::Add && ty(e.kids[0]->type).kind == hir::TypeKind::Ptr) {
            return "(" + a + " + " + b + ")"; // `p.add(n)`: unchecked, as trusted code is
        }
        if (opts_->paranoid) {
            if (op == BinOp::Add) {
                return checked("add", a, b, e);
            }
            if (op == BinOp::Sub) {
                return checked("sub", a, b, e);
            }
            if (op == BinOp::Mul) {
                return checked("mul", a, b, e);
            }
            if (op == BinOp::Div || op == BinOp::Rem) {
                division_checks(a, b, e);
            }
            if (op == BinOp::Shl || op == BinOp::Shr) {
                shift_check(b, e);
            }
        }
        switch (op) {
        case BinOp::Eq:
            return compare("==");
        case BinOp::Ne:
            return compare("!=");
        case BinOp::Lt:
            return compare("<");
        case BinOp::Le:
            return compare("<=");
        case BinOp::Gt:
            return compare(">");
        case BinOp::Ge:
            return compare(">=");
        case BinOp::Add:
            return plain("+"); // proven to fit (V0003)
        case BinOp::Sub:
            return plain("-");
        case BinOp::Mul:
            return plain("*");
        case BinOp::Div:
            return plain("/"); // proven: no division by zero, no MIN / -1 (V0009)
        case BinOp::Rem:
            return plain("%");
        case BinOp::AddWrap:
            return wide("+");
        case BinOp::SubWrap:
            return wide("-");
        case BinOp::MulWrap:
            return wide("*");
        case BinOp::BitAnd:
            return plain("&");
        case BinOp::BitOr:
            return plain("|");
        case BinOp::BitXor:
            return plain("^");
        case BinOp::Shl:
            return wide("<<"); // amount proven below the width (V0015)
        case BinOp::Shr:
            if (hir::int_info(ty(e.type).int_kind).is_signed) {
                return plain(">>"); // arithmetic shift: implementation-defined, not undefined
            }
            return wide(">>");
        case BinOp::Iff:
        case BinOp::Implies:
            problems_.emplace_back("a spec operator reached the backend");
            return "0";
        case BinOp::Range:
        case BinOp::RangeIncl:
            problems_.emplace_back("a range outside a `for` or a slicing");
            return "0";
        case BinOp::And:
        case BinOp::Or:
            break;
        }
        return "0";
    }

    // a && b, a || b. If b needs statements (a call, an if), they run only when b decides.
    // NOLINTNEXTLINE(misc-no-recursion)
    std::string junction(const hir::Expr& e) {
        const bool is_and = e.binop == ast::BinOp::And;
        const std::string a = expr(*e.kids[0]);
        const std::size_t mark = out_.size();
        ++indent_;
        const std::string b = expr(*e.kids[1]);
        --indent_;
        if (out_.size() == mark) {
            return "(" + a + (is_and ? " && " : " || ") + b + ")";
        }
        const std::string inner = out_.substr(mark);
        out_.resize(mark);
        const std::string t = "tmp_" + std::to_string(temps_++);
        put("bool " + t + " = " + a + ";");
        put(std::string("if (") + (is_and ? "" : "!") + t + ") {");
        out_ += inner;
        put("    " + t + " = " + b + ";");
        put("}");
        return t;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::string call(const hir::Expr& e) {
        const hir::Expr& f = *e.kids[0];
        if (f.kind == hir::ExprKind::Item && !fns_.contains(f.def) && f.text.valid() &&
            names_->str(f.text) == "expect" && e.kids.size() == 2) {
            // a test's check (keel-test(1)): a failed one stops the test, with where it stands
            const std::string c = expr(*e.kids[1]);
            put("if (!(" + bare(c) + ")) {");
            put("    keel_expect_failed(" + where(e.span) + ");");
            put("}");
            return "";
        }
        if (f.kind == hir::ExprKind::Item && !fns_.contains(f.def) && f.text.valid() &&
            names_->str(f.text).starts_with("slice_from_raw") && e.kids.size() == 3) {
            // keel-trusted(7): the slice of the n elements at p, as the fat pointer it is
            return "((" + ctype(e.type) + "){" + expr(*e.kids[1]) + ", " + expr(*e.kids[2]) + "})";
        }
        const std::string callee = expr(*e.kids[0]);
        std::string args;
        const hir::Type& fn = ty(e.kids[0]->type);
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const hir::TypeId param = fn.kind == hir::TypeKind::Fn && i - 1 < fn.params.size()
                                          ? fn.params[i - 1]
                                          : e.kids[i]->type;
            args += (i == 1 ? "" : ", ") + value(*e.kids[i], param);
        }
        const std::string c = callee + "(" + args + ")";
        if (unit(e.type)) {
            put(c + ";");
            return "";
        }
        const std::string t = "tmp_" + std::to_string(temps_++);
        put(ctype(e.type) + " " + t + " = " + c + ";"); // rule 1: a call is a statement
        return t;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::string if_expr(const hir::Expr& e) {
        const std::string c = expr(*e.kids[0]);
        const bool valued = !unit(e.type);
        const std::string t = valued ? temp(e.type) : "";
        put("if (" + bare(c) + ") {");
        branch(*e.kids[1], t, e.type);
        if (e.kids.size() > 2) {
            put("} else {");
            branch(*e.kids[2], t, e.type);
        }
        put("}");
        return t;
    }

    // A branch or block whose value (if `target` is not empty) is assigned to `target`.
    // NOLINTNEXTLINE(misc-no-recursion)
    void branch(const hir::Expr& e, const std::string& target, hir::TypeId type) {
        ++indent_;
        if (e.kind == hir::ExprKind::Block) {
            for (const hir::Stmt* s : e.stmts) {
                stmt(*s);
            }
            if (!e.kids.empty()) {
                line(e.kids[0]->span);
                const std::string v = value(*e.kids[0], type);
                target.empty() ? discard(v) : put(target + " = " + v + ";");
            }
        } else {
            const std::string v = value(e, type);
            target.empty() ? discard(v) : put(target + " = " + v + ";");
        }
        --indent_;
    }

    // NOLINTNEXTLINE(misc-no-recursion)
    std::string block(const hir::Expr& e) {
        if (e.stmts.empty()) {
            return e.kids.empty() ? "" : expr(*e.kids[0]);
        }
        const bool valued = !unit(e.type) && !e.kids.empty();
        const std::string t = valued ? temp(e.type) : "";
        put("{");
        branch(e, t, e.type);
        put("}");
        return t;
    }

    const hir::Module* m_;
    const Interner* names_;
    const SourceMap* sources_;
    const Options* opts_;
    std::string module_;
    std::map<DefId, const hir::Function*> fns_;
    std::vector<std::pair<std::string, std::optional<Span>>>
        hosted_only_; // C0003 (keel-build(1) TARGETS)
    std::map<DefId, const hir::Const*> consts_;
    std::map<const hir::Function*, std::size_t> tests_; // each test block's number
    std::string out_;
    int indent_ = 0;
    unsigned temps_ = 0;
    std::uint32_t last_line_ = 0;
    std::vector<std::string> problems_;
    std::string typedefs_;   // the array, slice, struct and enum types, each before its first use
    std::string equalities_; // enum `==` functions, each after those it calls
    std::string drops_;      // drop glue, each after what it calls (KEEL-073)
    std::set<std::string> dropped_;
    std::set<std::string> defined_;       // their names
    std::vector<const hir::Stmt*> loops_; // the enclosing loops, innermost last: their steps
    std::map<const hir::Expr*, std::string> places_; // an assignment's place, evaluated once
    hir::TypeId ret_;                                // the current function's return type
};

} // namespace

Output emit_c(const hir::Module& module, const Interner& names, const SourceMap& sources,
              const Options& options) {
    return Emitter(module, names, sources, options).run();
}

} // namespace keel::cgen
