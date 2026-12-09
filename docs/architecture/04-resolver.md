---
title: Name Resolution
section: architecture
summary: Builds the module graph, scopes and DefIds, and binds every name to its definition.
---

# Name Resolution

**Input:** parsed modules. **Output:** a `ModuleGraph`, a `DefTable` and the AST annotated with a `DefId` for every name use.

## 1. Model

- **One file is one module.** The path `std/mem.kl` is module `std.mem`. A directory is a namespace and is not a module by itself.
- A **package** is a directory with a `keel.toml`. Its modules form a crate that is compiled together.
- `use std.mem` brings `mem` into scope. `use std.mem.{copy, fill}` brings the names themselves. There are no glob imports. Every name's origin is visible in the file (P4).
- Items are visible inside their module. `pub` exports them. There are no other visibility levels.

```mermaid
flowchart LR
    subgraph pkg["package: ringbuf"]
        main["main.kl"] -->|"use ring"| ring["ring.kl"]
        ring -->|"use std.mem"| mem
    end
    subgraph std["package: std"]
        mem["std/mem.kl"] --> core["std/core.kl"]
        opt["std/option.kl"] --> core
    end
    main -->|"implicit prelude"| core
    main -->|"implicit prelude"| opt
```

## 2. Two passes

```mermaid
sequenceDiagram
    participant R as Resolver
    participant G as ModuleGraph
    participant T as DefTable
    R->>G: pass 1: discover modules from use declarations and paths
    G-->>R: topological order or cycle error N0004
    loop each module
        R->>T: pass 1b: declare every top-level item (DefId)
    end
    loop each module, each body
        R->>R: pass 2: walk scopes, bind names
        R->>T: lookup local, then module, then imports, then prelude
    end
```

Declaring all items first means order inside a file does not matter: functions can call functions defined below them.

**Module import cycles are an error (`N0004`).** This keeps the build order simple and makes incremental compilation easy. Mutual recursion *within* a module is fine.

## 3. Scopes

Lookup order: block scopes (innermost first), then function parameters, then module items and `use` imports (one namespace), then the prelude and built-in names. The rules are in keel-modules(7) NAMES IN A MODULE; this is how the resolver keeps them.

- Each scope is a small vector searched newest first, so a `let` that shadows an earlier one in the same block wins, and a block's names vanish when its scope is popped. A `let`'s initializer is resolved before its name is added, and a `for` or quantifier range before its variable.
- A struct's `invariant` gets a scope holding the struct's fields; a method's `self`, an invariant's and an alias's `where` get a SelfParam definition. `expect` is found only inside `test` items.
- An impl's methods get definitions but no module-level names: they are reached through a value or a path.
- Shadowing with `let` in a nested block is allowed. Shadowing a parameter in the same function is a warning (`W0003`), because it confuses contracts that use `old(x)`.
- Names in contracts can see the parameters, and `ensures` can also see `result`. `old(e)` is only valid inside `ensures` and loop invariants.

## 4. Outputs

`keel/resolve.h` (KEEL-020) gives a `Resolution` for one module:

- **`DefTable`**: every definition, as `Def { kind, name, span, is_pub, is_ghost, parent, decl }`. `parent` is a variant's enum or a field's struct, and `decl` is the AST node that declares it (null for built-in and prelude names). `DefKind` covers Fn, SpecFn, Lemma, Law, Struct, Enum, Variant, Alias, Trait, Const, Test, Import, Param, SelfParam, Local, Field, BuiltinType and BuiltinFn.
- **`uses`**: name-use node → `Use { def, deferred, span }`, for every NameExpr, named type, `self`, struct literal, `reveal`, an impl's trait, a pattern that refers, and a `FieldExpr` that names a variant (`State.Open`).
- **`decls`**: declaring node → `DefId`, for items, parameters, fields, variants, `let`/`var`/`for`, quantifier variables and pattern bindings.

Three cases have no definition:

- **Deferred:** a bare name that is no definition in scope but is a variant of some enum in scope (`Open` for `State.Open`). The type checker picks it from the expected type (keel-types(7)), so it is not an error here.
- **Defined twice:** a module-level name with two definitions. N0002 is reported, and every use refers to neither, so the result does not depend on item order (RES-001).
- **Unknown:** N0001, with the closest visible name suggested (OSA edit distance: at most 1 for names of up to four characters, 2 for longer ones, nothing on a tie).

One mistake, one message: nothing is reported inside an item with a syntax error, and there is no N0001 at all once an item was lost to one, since it might have defined the name.

`tests/tools/resolvedump.cpp` (`%{resolvedump}`) prints every use and its target until `keel check --dump-names` exists (KEEL-050).

## 5. Diagnostics

`N0001` unknown name, `N0002` duplicate definition, `N0003` private item, `N0004` import cycle (both KEEL-025), `N0005` `old` outside a postcondition or loop invariant, `N0006` `result` outside `ensures`, `N0007` `self` outside a method, and the warning `W0003` for a local that hides a parameter.

## 6. Laws

- **RES-001:** resolution does not depend on the order of items. A generated module and a shuffle of the same item nodes give the same target for every use, the same declarations and the same diagnostic codes.
- **RES-002:** every name-like node (found by the AST walk, not by the resolver) is resolved, declared, deferred or reported as N0001/N0007, and no name is both resolved and reported.
- **Built-in names** are exactly keel-modules(7) PRELUDE's (`prelude_matches_manual`), and every example that parses resolves with no N error.

## 7. As built: modules (KEEL-025)

**One resolution for the package.** `resolve(std::span<const Unit>)` takes every module of a package (its name and parsed file) and returns one `Resolution`: one `DefTable`, with `Def::module` saying whose each definition is, `modules` (names by index, the root's empty) and `imports` (the modules each one `use`s directly). Uses are keyed by AST node address, which is already unique across files. So the type checker and lowering run unchanged over one *program module* whose items are every module's (`driver/pipeline.cpp`). The single-module `resolve(module)` is the same call with one unit.

**Four phases** (section 2's two, with imports and cycles between them):

1. Declare each module's items into its own module scope. Modules are taken in name order, so nothing depends on the order the driver found the files in (RES-003).
2. Resolve each module's `use`s:
   - `use a.b` declares an `Import` and maps it to module `a.b` (`module_of_`).
   - `use a.b.{x}` binds `x` in this module's scope to the item's own `DefId`, so later passes never see an alias.
   - `member()` finds an item *defined* in that module, never one it only imported (no re-exports). It reports N0001 with the closest name, or N0003 if the item is not `pub`, and returns it anyway, so its uses get no further errors.
3. Cycles: a depth-first search in module order reports N0004 at the `use` that closes each cycle, with the cycle in the message.
4. Bodies, as before. `field()` resolves `geom.area` and `geom.Shape.Circle` through an import, and `resolve_path` does the same for paths (`geom.Pt { ... }`, patterns, types).

Each module's scope, ambiguity set and lost-item flag live in `UnitState`. `each_unit()` swaps them into the members the single-module code always used, so that code did not change.

**Std.** `use std.io` stays W1's built-in. Every other `std` import, whole or by name, is an opaque `Import` until KEEL-090 makes std real modules.

**Privacy past resolution.** Fields, methods and a type's functions are found by the type checker, so it reports their N0003 (`types.cpp visible()`, using the checked item's module).

