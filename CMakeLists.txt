cmake_minimum_required(VERSION 3.25)
project(keel VERSION 0.0.0 DESCRIPTION "Keel: a proof-carrying systems language" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()
string(COMPARE EQUAL "${CMAKE_BUILD_TYPE}" "Debug" _is_debug)

option(KEEL_WARNINGS_AS_ERRORS "Treat warnings as errors"                       ON)
option(KEEL_ASSERTIONS         "Enable KEEL_ASSERT internal invariant checks"    ${_is_debug})
option(KEEL_STRICT_Z3          "Fail unless Z3 matches KEEL_Z3_PINNED (CI sets ON)" OFF)
option(KEEL_COVERAGE           "Instrument for coverage (GCC)"                  OFF)
option(KEEL_BUILD_TESTS        "Build tests"                                     ON)
option(KEEL_FUZZ              "Build fuzz targets as libFuzzer binaries (Clang)" OFF)
set(KEEL_SANITIZE "" CACHE STRING "Sanitizers to enable, e.g. address,undefined")
set(KEEL_Z3_MINIMUM 4.13.0)   # ADR-0012
# The last wave whose features are implemented. Manual examples tagged for this wave or earlier run as
# tests (label `manual`, Testing Strategy §7). Raise it when a wave's exit gate is met.
set(KEEL_IMPLEMENTED_WAVE 5)
set(KEEL_Z3_PINNED  4.13)     # ADR-0012: the version CI proves with

include(KeelOptions)

find_package(Z3 ${KEEL_Z3_MINIMUM} REQUIRED)
if(NOT Z3_VERSION MATCHES "^${KEEL_Z3_PINNED}\\.")
    set(_msg "Z3 ${Z3_VERSION} differs from the pinned ${KEEL_Z3_PINNED}.x used by CI. Proofs may "
             "pass or time out differently; CI is authoritative (ADR-0012).")
    if(KEEL_STRICT_Z3)
        message(FATAL_ERROR ${_msg})
    endif()
    message(WARNING ${_msg})
endif()
message(STATUS "Keel: Z3 ${Z3_VERSION} at ${Z3_LIBRARY}")

set(KEEL_CVC5 AUTO CACHE STRING "The cvc5 backend: AUTO (when found), ON (required) or OFF")
set_property(CACHE KEEL_CVC5 PROPERTY STRINGS AUTO ON OFF)
set(KEEL_CVC5_PINNED 1.3)     # KEEL-043: the version CI cross-checks with
include(KeelCvc5)

include(KeelLibrary)
add_subdirectory(compiler)

if(KEEL_BUILD_TESTS)
    enable_testing()
    include(KeelTesting)         # doctest, RapidCheck, nlohmann/json (tests and tools only)
    add_subdirectory(tools/ktest)
    add_subdirectory(tests)
endif()
