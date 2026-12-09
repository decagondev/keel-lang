# keel-errors(7) is embedded in the compiler for `keel explain` (KEEL-103).
file(READ ${PROJECT_SOURCE_DIR}/manual/keel-errors.7.md KEEL_ERRORS_MD)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/manual/keel-errors.7.md)
configure_file(src/errors_manual.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/errors_manual.cpp @ONLY)

# keel-agents(7) too, for `keel guide` and the AGENTS.md of `keel new` (KEEL-105).
file(READ ${PROJECT_SOURCE_DIR}/manual/keel-agents.7.md KEEL_AGENTS_MD)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/manual/keel-agents.7.md)
configure_file(src/agents_manual.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/agents_manual.cpp @ONLY)

# The standard library's Keel modules (std/*.kl) are embedded too, so `use std.spec` needs no
# install path (KEEL-096): std/spec.kl is module `std.spec`.
file(GLOB_RECURSE KEEL_STD_FILES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/std/*.kl)
list(SORT KEEL_STD_FILES)
set(KEEL_STD_ENTRIES "")
foreach(f ${KEEL_STD_FILES})
    file(RELATIVE_PATH rel ${PROJECT_SOURCE_DIR}/std ${f})
    string(REGEX REPLACE "\\.kl$" "" mod ${rel})
    string(REPLACE "/" "." mod ${mod})
    file(READ ${f} text)
    string(APPEND KEEL_STD_ENTRIES
        "    {\"std.${mod}\", \"std/${rel}\", R\"KEEL_STD(${text})KEEL_STD\"},\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${f})
endforeach()
configure_file(src/std_sources.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/std_sources.cpp @ONLY)

keel_add_library(driver
    SOURCES      src/driver.cpp src/pipeline.cpp src/build.cpp src/errors_entry.cpp src/manifest.cpp
                 src/audit.cpp src/project.cpp src/guide.cpp
                 ${CMAKE_CURRENT_BINARY_DIR}/agents_manual.cpp
                 ${CMAKE_CURRENT_BINARY_DIR}/errors_manual.cpp
                 ${CMAKE_CURRENT_BINARY_DIR}/std_sources.cpp
    PUBLIC_DEPS  lex resolve types hir diag proof smt
    PRIVATE_DEPS vc cgen erase own fmt doc parse)
target_compile_definitions(keel_driver PRIVATE KEEL_VERSION="${PROJECT_VERSION}")
# keel-diagnostics(5) SARIF (KEEL-104): rules link to keel-errors(7) on the docs site.
set(KEEL_DOCS_URL "https://keel-lang.vortixwave.com/" CACHE STRING
    "The docs site, ending in /: SARIF rules' helpUri and informationUri")
if(NOT KEEL_DOCS_URL MATCHES "^https?://.*/$")
    message(FATAL_ERROR "KEEL_DOCS_URL must be an http(s) URL ending in /, not `${KEEL_DOCS_URL}`")
endif()
target_compile_definitions(keel_driver PRIVATE KEEL_DOCS_URL="${KEEL_DOCS_URL}")
# keel-audit(1): the lines of C that keel writes for std's compiler-written functions, the regions
# TRUSTED BEGIN to END and DEVICE BEGIN to END of cgen.cpp, markers included (as the budget tests
# count them: regress/cgen/trusted-budget.ktest, regress/cgen/mmio-budget.ktest).
set(KEEL_CGEN_CPP ${PROJECT_SOURCE_DIR}/compiler/cgen/src/cgen.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${KEEL_CGEN_CPP})
file(READ ${KEEL_CGEN_CPP} keel_cgen)
set(KEEL_COMPILER_C_LINES 0)
foreach(region TRUSTED DEVICE)
    string(FIND "${keel_cgen}" "==== ${region} BEGIN" keel_from)
    string(FIND "${keel_cgen}" "==== ${region} END" keel_to)
    if(keel_from LESS 0 OR keel_to LESS keel_from)
        message(FATAL_ERROR "keel: cgen.cpp has no ${region} BEGIN ... END region")
    endif()
    math(EXPR keel_len "${keel_to} - ${keel_from}")
    string(SUBSTRING "${keel_cgen}" ${keel_from} ${keel_len} keel_region)
    string(REGEX MATCHALL "\n" keel_newlines "${keel_region}")
    list(LENGTH keel_newlines keel_n)
    math(EXPR KEEL_COMPILER_C_LINES "${KEEL_COMPILER_C_LINES} + ${keel_n} + 1") # its END line
endforeach()
target_compile_definitions(keel_driver PRIVATE KEEL_COMPILER_C_LINES=${KEEL_COMPILER_C_LINES})
target_include_directories(keel_driver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src) # errors_manual.h

# The `keel` binary (keel(1)): build/<preset>/bin/keel.
add_executable(keel src/main.cpp)
target_link_libraries(keel PRIVATE keel_driver keel_warnings)
set_target_properties(keel PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
