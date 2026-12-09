# The library dependency diagram from docs/architecture/00-overview.md §3, as data.
# RULE: edit this file and that diagram together, in the same PR.
#
# Safe to include in script mode (cmake -P); it defines data and pure functions only.

# Bottom to top. Every edge must point to a library listed earlier (law LAYER-001).
set(KEEL_LAYER_ORDER
    support diag lex ast parse resolve hir types own
    logic vc smt proof erase cgen fmt doc driver lsp)

# Direct edges exactly as drawn in the diagram. A library may link anything *reachable* from it.
set(KEEL_EDGES_support "")
set(KEEL_EDGES_diag    support)
set(KEEL_EDGES_lex     diag)
set(KEEL_EDGES_ast     support)
set(KEEL_EDGES_parse   lex ast)
set(KEEL_EDGES_resolve ast diag)
set(KEEL_EDGES_hir     ast)
set(KEEL_EDGES_types   resolve hir)
set(KEEL_EDGES_own     hir diag)
set(KEEL_EDGES_logic   support)
set(KEEL_EDGES_vc      hir logic)
set(KEEL_EDGES_smt     logic)
set(KEEL_EDGES_proof   vc smt diag)
set(KEEL_EDGES_erase   hir)
set(KEEL_EDGES_cgen    hir)
set(KEEL_EDGES_fmt     parse)
set(KEEL_EDGES_doc     fmt)
set(KEEL_EDGES_driver  proof cgen erase own types fmt doc)
set(KEEL_EDGES_lsp     driver)

# keel_reachable(<lib> <out-var>): every library reachable from <lib> (transitive closure).
function(keel_reachable lib out)
    set(seen "")
    set(todo ${KEEL_EDGES_${lib}})
    while(todo)
        list(POP_FRONT todo next)
        if(NOT next IN_LIST seen)
            list(APPEND seen ${next})
            list(APPEND todo ${KEEL_EDGES_${next}})
        endif()
    endwhile()
    set(${out} ${seen} PARENT_SCOPE)
endfunction()

# keel_check_dep(<lib> <dep>): FATAL_ERROR unless <dep> is reachable from <lib> (law LAYER-003).
function(keel_check_dep lib dep)
    if(NOT lib IN_LIST KEEL_LAYER_ORDER)
        message(FATAL_ERROR "keel_${lib} is not in KEEL_LAYER_ORDER (cmake/KeelLayers.cmake)")
    endif()
    keel_reachable(${lib} allowed)
    if(NOT dep IN_LIST allowed)
        message(FATAL_ERROR
            "keel_${lib} may not depend on keel_${dep}: there is no path ${lib} -> ${dep} in the "
            "layer diagram. Allowed: ${allowed}. To change the architecture, update "
            "docs/architecture/00-overview.md §3 and cmake/KeelLayers.cmake in the same PR.")
    endif()
endfunction()

# keel_check_layer_table(): every edge points down, so the graph is acyclic (law LAYER-001).
function(keel_check_layer_table)
    set(below "")
    foreach(lib IN LISTS KEEL_LAYER_ORDER)
        foreach(dep IN LISTS KEEL_EDGES_${lib})
            if(NOT dep IN_LIST below)
                message(FATAL_ERROR "edge ${lib} -> ${dep} does not point down KEEL_LAYER_ORDER")
            endif()
        endforeach()
        list(APPEND below ${lib})
    endforeach()
endfunction()
