# Test harness (pulled forward into KEEL-003 from KEEL-006): doctest for examples, RapidCheck for laws.
# Both are fetched as source at pinned commits; SYSTEM keeps their warnings out of our -Werror.
include(FetchContent)
FetchContent_Declare(doctest SYSTEM
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        ae7a13539fb71f270b87eb2e874fbac80bc8dda2)   # v2.4.11
FetchContent_Declare(rapidcheck SYSTEM
    GIT_REPOSITORY https://github.com/emil-e/rapidcheck.git
    GIT_TAG        2c3c4365aca21ef4e612768fdc95b1ce8b39a651)   # master, 2025 (no release tags upstream)
FetchContent_Declare(nlohmann_json SYSTEM   # tests only: an independent JSON parser for DIAG-001/004
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03)   # v3.11.3
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(doctest rapidcheck nlohmann_json)
include(${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake)

set(KEEL_LAW_CASES 10000 CACHE STRING "RapidCheck cases per law (KEEL-003 acceptance: 10000)")

# keel_add_tests(<lib> unit|prop SOURCES ... [TEST_LIBS ...]): one test executable per library and
# kind, linking only that library plus test-only helpers (tests obey the layering too). Every doctest
# case becomes a ctest test labelled <kind>.
function(keel_add_tests lib kind)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "SOURCES;TEST_LIBS")
    set(exe keel_${kind}_${lib})
    add_executable(${exe} ${arg_SOURCES} ${PROJECT_SOURCE_DIR}/tests/harness/main.cpp)
    target_include_directories(${exe} PRIVATE ${PROJECT_SOURCE_DIR}/tests/harness)
    target_link_libraries(${exe} PRIVATE keel_${lib} doctest::doctest keel_warnings ${arg_TEST_LIBS}
        $<$<STREQUAL:${kind},prop>:rapidcheck>)
    set(env "")
    if(kind STREQUAL "prop")
        set(env "RC_PARAMS=max_success=${KEEL_LAW_CASES}")
    endif()
    doctest_discover_tests(${exe} TEST_PREFIX "${lib}/" PROPERTIES LABELS ${kind} ENVIRONMENT "${env}")
endfunction()
