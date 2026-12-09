# cvc5, the second solver (keel-prove(1) CROSS-CHECKING, KEEL-043). Optional: found through its
# CMake config under CVC5_ROOT (or cvc5_DIR, or the usual paths). CI uses the pinned static release
# that `tools/ci/lane.sh deps` downloads. Sets KEEL_HAVE_CVC5 and KEEL_CVC5_VERSION.
#
# KEEL_CVC5: AUTO builds the backend when cvc5 is found, ON fails without it, OFF never builds it.

set(KEEL_HAVE_CVC5 OFF)
set(KEEL_CVC5_VERSION "")
if(NOT KEEL_CVC5 STREQUAL "OFF")
    set(_hints "")
    if(CVC5_ROOT)
        list(APPEND _hints "${CVC5_ROOT}")
    endif()
    if(DEFINED ENV{CVC5_ROOT})
        list(APPEND _hints "$ENV{CVC5_ROOT}")
    endif()
    find_package(cvc5 CONFIG QUIET HINTS ${_hints})
    if(cvc5_FOUND AND TARGET cvc5::cvc5)
        # The static release's config names its static dependencies bare (cadical, picpoly,
        # picpolyxx, gmp) without targets: give them targets from the same lib directory.
        get_target_property(_configs cvc5::cvc5 IMPORTED_CONFIGURATIONS)
        list(GET _configs 0 _config)
        get_target_property(_lib cvc5::cvc5 IMPORTED_LOCATION_${_config})
        get_filename_component(_dir "${_lib}" DIRECTORY)
        foreach(_dep cadical picpoly picpolyxx gmp)
            if(NOT TARGET ${_dep} AND EXISTS "${_dir}/lib${_dep}.a")
                add_library(${_dep} STATIC IMPORTED GLOBAL)
                set_target_properties(${_dep} PROPERTIES IMPORTED_LOCATION "${_dir}/lib${_dep}.a")
            endif()
        endforeach()
        if(TARGET picpolyxx AND TARGET picpoly) # picpolyxx needs picpoly, after it on the line
            set_property(TARGET picpolyxx APPEND PROPERTY INTERFACE_LINK_LIBRARIES picpoly gmp)
        endif()
        set(KEEL_HAVE_CVC5 ON)
        set(KEEL_CVC5_VERSION "${cvc5_VERSION}")
        if(NOT KEEL_CVC5_VERSION MATCHES "^${KEEL_CVC5_PINNED}\\.")
            message(WARNING "cvc5 ${KEEL_CVC5_VERSION} differs from the pinned ${KEEL_CVC5_PINNED}.x "
                            "that CI cross-checks with")
        endif()
        message(STATUS "Keel: cvc5 ${KEEL_CVC5_VERSION} at ${_dir}")
    elseif(KEEL_CVC5 STREQUAL "ON")
        message(FATAL_ERROR "KEEL_CVC5=ON, but no cvc5 was found: set CVC5_ROOT to an install of "
                            "cvc5 ${KEEL_CVC5_PINNED} (tools/ci/lane.sh deps downloads one)")
    else()
        message(STATUS "Keel: no cvc5 (optional; --cross cvc5 is refused)")
    endif()
endif()
