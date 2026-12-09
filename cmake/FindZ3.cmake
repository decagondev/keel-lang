# FindZ3: locate Z3 and create the imported target Z3::libz3. Sets Z3_FOUND and Z3_VERSION.
#
# Search order: Z3's own Z3Config.cmake (source installs), then headers + library anywhere on the
# usual paths or under Z3_ROOT (Homebrew, apt, or the pip `z3-solver` wheel).
#
# Z3_VERSION is read by *running* Z3_get_version(), because the pip wheel ships no z3_version.h
# (ADR-0012). The result is cached per library path.

find_package(Z3 CONFIG QUIET NO_MODULE)
if(Z3_FOUND AND TARGET z3::libz3)
    if(NOT TARGET Z3::libz3)
        add_library(Z3::libz3 ALIAS z3::libz3)
    endif()
    # Config mode sets Z3_VERSION from Z3ConfigVersion.cmake; older Z3 configs only set _STRING.
    if(NOT Z3_VERSION AND Z3_VERSION_STRING)
        set(Z3_VERSION ${Z3_VERSION_STRING})
    endif()
    get_target_property(Z3_LIBRARY z3::libz3 LOCATION)
    get_target_property(Z3_INCLUDE_DIR z3::libz3 INTERFACE_INCLUDE_DIRECTORIES)
else()
    find_path(Z3_INCLUDE_DIR z3.h PATH_SUFFIXES include include/z3 z3)
    find_library(Z3_LIBRARY NAMES z3 libz3 PATH_SUFFIXES lib lib64 bin)

    if(Z3_INCLUDE_DIR AND Z3_LIBRARY AND NOT Z3_VERSION_FOR STREQUAL Z3_LIBRARY)
        set(_probe ${CMAKE_BINARY_DIR}/CMakeFiles/keel_z3_version.cpp)
        file(WRITE ${_probe} [=[
#include <z3.h>
#include <cstdio>
int main() { unsigned a, b, c, d; Z3_get_version(&a, &b, &c, &d); std::printf("%u.%u.%u", a, b, c); }
]=])
        try_run(_run_ok _compile_ok ${CMAKE_BINARY_DIR}/CMakeFiles/keel_z3_probe ${_probe}
            CMAKE_FLAGS "-DINCLUDE_DIRECTORIES=${Z3_INCLUDE_DIR}"
            LINK_LIBRARIES ${Z3_LIBRARY}
            COMPILE_OUTPUT_VARIABLE _compile_log
            RUN_OUTPUT_VARIABLE _version)
        if(_compile_ok AND _run_ok EQUAL 0)
            set(Z3_VERSION ${_version} CACHE INTERNAL "Detected Z3 version")
            set(Z3_VERSION_FOR ${Z3_LIBRARY} CACHE INTERNAL "Library Z3_VERSION was detected for")
        else()
            message(WARNING "Found Z3 at ${Z3_LIBRARY} but could not run Z3_get_version():\n${_compile_log}")
        endif()
    endif()

    if(Z3_INCLUDE_DIR AND Z3_LIBRARY AND NOT TARGET Z3::libz3)
        add_library(Z3::libz3 UNKNOWN IMPORTED)
        set_target_properties(Z3::libz3 PROPERTIES
            IMPORTED_LOCATION ${Z3_LIBRARY}
            INTERFACE_INCLUDE_DIRECTORIES ${Z3_INCLUDE_DIR})
    endif()
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Z3
    REQUIRED_VARS Z3_LIBRARY Z3_INCLUDE_DIR Z3_VERSION
    VERSION_VAR Z3_VERSION
    REASON_FAILURE_MESSAGE
        "Install Z3 >= 4.13: `brew install z3`, or `pip install z3-solver==4.13.4.0` and configure with -DZ3_ROOT=<dir of the z3 python package>. See docs/06-engineering-standards.md §3a.")
