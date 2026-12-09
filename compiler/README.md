# compiler/

Stage-0 compiler in C++20. One directory per library. See [docs/architecture/00-overview.md](../docs/architecture/00-overview.md) for responsibilities and the allowed dependency graph.

## Layout of every library

```text
<lib>/include/keel/<lib>.h   the only header other libraries may include
<lib>/src/<lib>.cpp          includes its own header first (proves it is self-contained)
<lib>/CMakeLists.txt         one keel_add_library(...) call
```

The layering is **enforced**, not just documented:
- `cmake/KeelLayers.cmake` encodes the architecture diagram. Linking a library the diagram does not allow fails at configure time.
- Each library sees only the include directories of libraries it links, so an upward `#include` fails to compile.
- `ctest -L smoke` checks both rules (laws LAYER-001 to LAYER-003).

To **add a library**: add it to `KEEL_LAYER_ORDER` and its edges in `cmake/KeelLayers.cmake`, add it to the diagram, and create the three files above. Nothing else is needed.

| Library | Doc | First ticket |
|---|---|---|
| support | architecture/01 | KEEL-003 |
| diag | architecture/01 | KEEL-004 |
| lex | architecture/02 | KEEL-010 |
| ast, parse | architecture/03 | KEEL-012 |
| resolve | architecture/04 | KEEL-020 |
| hir, types | architecture/05 | KEEL-021 |
| own | architecture/06 | KEEL-070 |
| logic, vc | architecture/07 | KEEL-030, KEEL-032 |
| smt, proof | architecture/08 | KEEL-031, KEEL-035 |
| erase, cgen | architecture/09 | KEEL-052, KEEL-053 |
| driver | architecture/10 | KEEL-050 |
| fmt, lsp | architecture/12 | KEEL-100, KEEL-102 |
