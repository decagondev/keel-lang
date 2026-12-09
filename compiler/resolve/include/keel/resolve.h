// keel/resolve.h: the public interface of keel_resolve, and the only header other libraries may
// include. Responsibility: name resolution: scopes and DefIds (one module: KEEL-020; the module
// graph and imports: KEEL-025). Design: docs/architecture/04-resolver.md. Rules: keel-modules(7)
// NAMES IN A MODULE.
#pragma once

#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/support.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace keel::resolve {

enum class DefKind : std::uint8_t {
    Fn,
    SpecFn,
    Lemma,
    Law,
    Struct,
    Enum,
    Variant,
    Alias,
    Trait,
    Const,
    Test,
    Import, // `use a.b` defines `b`; what it names is KEEL-025's business
    Param,
    SelfParam,   // `self` in a method, a struct's invariant or an alias's `where`
    Local,       // let, var, ghost let, for, quantifier and pattern variables
    Field,       // a struct's field; a bare name only inside that struct's invariant
    BuiltinType, // u32, bool, int, seq, ...
    BuiltinFn,   // panic, unreachable, expect
    TypeParam,   // `T` of impl<T> or fn f<T> (KEEL-090, KEEL-027)
    ConstParam,  // `N` of struct Buf<const N: usize>: a usize value, and a length (KEEL-125)
    SelfType,    // `Self` in a trait (the implementing type) or an impl (its type), KEEL-028
};
[[nodiscard]] std::string_view kind_name(DefKind kind) noexcept; // "fn", "local", "builtin type"

using DefId = keel::DefId; // defined in support, so HIR can name definitions too

struct Def {
    DefKind kind = DefKind::Local;
    Symbol name;
    Span span; // the declaring name; empty for built-in and prelude names
    bool is_pub = false;
    bool is_ghost = false;    // ghost let
    bool is_mut = false;      // var: the only kind of local that may be assigned (T0006)
    DefId parent;             // a variant's enum, a field's struct
    std::uint32_t module = 0; // which module of the package defines it (KEEL-025)
    const void* decl =
        nullptr; // the declaring AST node (an Item, Param, LetStmt, ...); null if built in
};

class DefTable {
  public:
    DefId add(Def def);
    [[nodiscard]] const Def& operator[](DefId id) const;
    [[nodiscard]] std::size_t size() const noexcept { return defs_.size(); }
    [[nodiscard]] std::span<const Def> all() const noexcept { return defs_; }

  private:
    std::vector<Def> defs_;
};

// What one name use refers to. `deferred`: a bare enum variant (`Open` for `State.Open`), which the
// type checker picks from the expected type (keel-modules(7)); `def` is then invalid. An invalid
// `def` without `deferred` is a name defined twice in the module: N0002 was reported, and the use
// refers to neither definition, whatever their order.
struct Use {
    DefId def;
    bool deferred = false;
    Span span; // the name as written: a path's head, or the variant in `State.Open`
};

// The result of resolving a module. Keys are AST node addresses:
//   uses:  NameExpr, NamedType, SelfValue, StructLitExpr, RevealStmt, an ImplItem (its trait),
//          a pattern that refers (Path, Tuple, Struct, a Binding that names a variant or const),
//          and a FieldExpr that names an enum's variant (`State.Open`).
//   decls: every Item, Param, Field, Variant, LetStmt, VarStmt, ForStmt, QuantExpr variable
//          (the QuantExpr for a range binder, each Param for typed ones) and binding pattern.
struct Resolution {
    DefTable defs;
    std::vector<DefId>
        items; // the module's items in source order (not impl members, not built-ins)
    std::unordered_map<const void*, Use> uses;
    std::unordered_map<const void*, DefId> decls;
    // The package's modules (KEEL-025), by index (Def::module): each one's name (`net.ipv4`; the
    // root's is empty), and the modules it `use`s directly, sorted.
    std::vector<std::string> modules;
    std::vector<std::vector<std::uint32_t>> imports;
    // Each `Self` (DefKind::SelfType): the trait or impl it is in (KEEL-028).
    std::unordered_map<DefId, const ast::Item*> self_types;
    [[nodiscard]] const Use* use_of(const void* node) const;
    [[nodiscard]] DefId decl_of(const void* node) const;
};

// One module of a package (keel-modules(7)): its name (`net.ipv4`; the root's is empty) and its
// parsed file.
struct Unit {
    std::string name;
    const ast::Module* module = nullptr;
};

// Resolves every name in a package's modules together, reporting N0001 to N0007 and W0003. Each
// module has its own scope; `use` imports another module, or items of it, which must be `pub`
// (N0003); a cycle of imports is N0004. Nothing is reported inside an item with a syntax error,
// and no N0001 in a module that lost an item entirely (keel-errors(7): one mistake, one message).
// The result does not depend on the order of `units`. Built-in names are interned into `names`.
[[nodiscard]] Resolution resolve(std::span<const Unit> units, Interner& names, DiagSink& diags);

// One module: a package of one file.
[[nodiscard]] Resolution resolve(const ast::Module& module, Interner& names, DiagSink& diags);

// Damerau (optimal string alignment) edit distance, for "did you mean". Exposed for tests.
[[nodiscard]] std::size_t edit_distance(std::string_view a, std::string_view b);

} // namespace keel::resolve
