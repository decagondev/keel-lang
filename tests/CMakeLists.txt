# Test lanes are selected with labels: ctest -L smoke | regress | unit | prop | selfhost

find_package(Python3 COMPONENTS Interpreter REQUIRED) # before KEEL_KTEST_DEFS uses it (BUG-0010)

# keel-lsp(1)'s acceptance (KEEL-102): proof status within 1 s of an edit on the examples; a
# sanitized or instrumented build is several times slower, so it gets 10.
if(KEEL_SANITIZE OR KEEL_COVERAGE)
    set(KEEL_LSP_PROOF_SECONDS 10)
else()
    set(KEEL_LSP_PROOF_SECONDS 1)
endif()

# Substitutions every ktest file may use (manual/ktest.1.md). Add new ones here.
set(KEEL_KTEST_DEFS -D diag_fixture=$<TARGET_FILE:keel_diag_fixture>
    -D parsedump=$<TARGET_FILE:keel_parsedump> -D resolvedump=$<TARGET_FILE:keel_resolvedump> -D checkdump=$<TARGET_FILE:keel_checkdump> -D cgendump=$<TARGET_FILE:keel_cgendump> -D lexdump=$<TARGET_FILE:keel_lexdump> -D frontdump=$<TARGET_FILE:keel_frontdump> -D namedump=$<TARGET_FILE:keel_namedump> -D typedump=$<TARGET_FILE:keel_typedump> -D owndump=$<TARGET_FILE:keel_owndump> -D keel=$<TARGET_FILE:keel>
    -D python=${Python3_EXECUTABLE} -D lsp_proof_seconds=${KEEL_LSP_PROOF_SECONDS})

# keel_add_ktests(<dir> <label> [TIMEOUT <seconds>]): one ctest test per .kl/.ktest file under
# <dir>, skipping fixtures/ and Inputs/ (the same rule as ktest's own directory search), and cvc5/
# in a keel built without cvc5. New files
# are picked up on the next build. TIMEOUT is ktest's per-command limit (default 60).
function(keel_add_ktests dir label)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "TIMEOUT" "")
    set(limit)
    if(arg_TIMEOUT)
        set(limit --timeout ${arg_TIMEOUT})
    endif()
    file(GLOB_RECURSE files CONFIGURE_DEPENDS ${dir}/*.kl ${dir}/*.ktest)
    foreach(file IN LISTS files)
        file(RELATIVE_PATH rel ${dir} ${file})
        if(rel MATCHES "(^|/)(fixtures|Inputs)/")
            continue()
        endif()
        if(rel MATCHES "(^|/)cvc5/" AND NOT KEEL_HAVE_CVC5) # KEEL-043: cvc5 is optional
            continue()
        endif()
        add_test(NAME ${label}/${rel} COMMAND ktest -q ${limit} ${KEEL_KTEST_DEFS} ${file})
        set_tests_properties(${label}/${rel} PROPERTIES LABELS ${label})
    endforeach()
endfunction()

add_subdirectory(tools)
add_subdirectory(smoke)
add_subdirectory(unit)
add_subdirectory(prop)
add_subdirectory(fuzz)
keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/smoke smoke)
keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/regress regress)
# The proof corpus (docs/architecture/07-verification.md section 10): must_pass proves, must_fail
# fails with exactly its EXPECT-CODEs (VC-001). 300 s: the determinism tests (PROOF-002) prove the
# whole corpus dozens of times, which a sanitizer build takes minutes to do.
# The corpus files that import std.str prove it in each run of the cache and determinism tests:
# sanitized or instrumented builds, several times slower, get three times as long (KEEL-093).
# 600 s since KEEL-132: cache-map.ktest proves std.map's five instances four times, 197 s alone.
if(KEEL_SANITIZE OR KEEL_COVERAGE)
    set(KEEL_PROOFS_TIMEOUT 900)
else()
    set(KEEL_PROOFS_TIMEOUT 600)
endif()
keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/proofs proofs TIMEOUT ${KEEL_PROOFS_TIMEOUT})
# keel prove --smt-out replayed with the z3 binary (KEEL-039), when there is one.
find_program(KEEL_Z3_EXECUTABLE z3)
if(KEEL_Z3_EXECUTABLE)
    set(KEEL_KTEST_DEFS ${KEEL_KTEST_DEFS} -D z3=${KEEL_Z3_EXECUTABLE})
    keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/smt-replay smt-replay TIMEOUT 300)
else()
    message(STATUS "keel: no z3 binary, so the --smt-out replay tests are not registered")
endif()
# RT-001 (KEEL-084): CBMC proves the freestanding runtime, rt/keel_rt_free.c. Under KEEL_CI=1 a
# missing cbmc is a configure error, so CI cannot skip the proof.
find_program(KEEL_CBMC_EXECUTABLE cbmc)
if(KEEL_CBMC_EXECUTABLE)
    set(KEEL_KTEST_DEFS ${KEEL_KTEST_DEFS} -D cbmc=${KEEL_CBMC_EXECUTABLE})
    keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/cbmc cbmc TIMEOUT 600)
elseif("$ENV{KEEL_CI}" STREQUAL "1")
    message(FATAL_ERROR "keel: KEEL_CI=1 needs cbmc for the runtime's proofs (RT-001)")
else()
    message(STATUS "keel: no cbmc, so the runtime's CBMC proofs (RT-001) are not registered")
endif()
# KEEL-084, KEEL-086: freestanding programs booted on QEMU: riscv64 on the virt machine, x86_64
# (examples/kernel/hello) on the PC. Under KEEL_CI=1 on Linux a missing qemu-system-riscv64 or
# qemu-system-x86_64 is a configure error (tools/ci/lane.sh deps installs them).
find_program(KEEL_QEMU_RISCV64 qemu-system-riscv64)
find_program(KEEL_QEMU_X86_64 qemu-system-x86_64)
if(KEEL_QEMU_RISCV64 AND KEEL_QEMU_X86_64)
    set(KEEL_KTEST_DEFS ${KEEL_KTEST_DEFS} -D qemu_riscv64=${KEEL_QEMU_RISCV64}
                        -D qemu_x86_64=${KEEL_QEMU_X86_64})
    keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/boot boot)
elseif("$ENV{KEEL_CI}" STREQUAL "1" AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "keel: KEEL_CI=1 needs qemu-system-riscv64 and qemu-system-x86_64 for the "
                        "boot tests (KEEL-084, KEEL-086)")
else()
    message(STATUS "keel: no qemu-system-riscv64 or qemu-system-x86_64, so the boot tests are not "
                   "registered")
endif()
# Differential runs (docs/architecture/09-codegen.md section 6): every C compiler, -O1 and -O2,
# sanitizers, -Wall -Wextra -Werror -pedantic; all print the same.
# A run proves its program, then builds it on every compiler and level, about twenty builds: twice
# as long as proofs get (KEEL-132: run/map.kl proves five map instances and took 217 s under the
# whole suite's load; under the sanitizers and coverage its builds alone take minutes)
math(EXPR KEEL_RUN_TIMEOUT "${KEEL_PROOFS_TIMEOUT} * 2")
keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/run run TIMEOUT ${KEEL_RUN_TIMEOUT})

# The self-hosted compiler (KEEL-111, docs/architecture/13-bootstrap.md section 7): keelc/ builds
# (proving every obligation), trusts nothing of its own, and each stage prints what the C++ one
# does on every corpus file. keelc is built once, by the fixture `keelc`, and the diff tests use
# that binary (%{keelc}): its build proves 4,500+ obligations, which took 14 minutes at KEEL-136,
# and was repeated by each test before.
set(KEEL_SELFHOST_DIR ${CMAKE_CURRENT_BINARY_DIR}/selfhost-keelc)
# A sanitized keel proves keelc several times slower: over an hour at KEEL-136.
if(KEEL_SANITIZE OR KEEL_COVERAGE)
    set(KEEL_KEELC_TIMEOUT 10800)
else()
    # x8: keelc grew with lowering (KEEL-138), and a debug build beside other tests passed x4.
    math(EXPR KEEL_KEELC_TIMEOUT "${KEEL_PROOFS_TIMEOUT} * 8")
endif()
add_test(NAME selfhost/build-keelc
         COMMAND ${CMAKE_COMMAND} -D keel=$<TARGET_FILE:keel> -D source=${PROJECT_SOURCE_DIR}/keelc
                 -D dir=${KEEL_SELFHOST_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/selfhost/build-keelc.cmake)
set_tests_properties(selfhost/build-keelc PROPERTIES LABELS selfhost FIXTURES_SETUP keelc
                     TIMEOUT ${KEEL_KEELC_TIMEOUT})
# A sanitized keel needs over 4 GB to build keelc, which outgrew a 7 GB machine alongside other
# tests at KEEL-138 (killed out of memory): it builds alone there.
if(KEEL_SANITIZE OR KEEL_COVERAGE)
    set_tests_properties(selfhost/build-keelc PROPERTIES RUN_SERIAL TRUE)
endif()
list(APPEND KEEL_KTEST_DEFS -D keelc=${KEEL_SELFHOST_DIR}/.keel/build/keelc)
keel_add_ktests(${CMAKE_CURRENT_SOURCE_DIR}/selfhost selfhost TIMEOUT ${KEEL_PROOFS_TIMEOUT})
foreach(t lex-diff parse-diff resolve-diff check-diff hir-diff kir-diff own-diff)
    set_tests_properties(selfhost/${t}.ktest PROPERTIES FIXTURES_REQUIRED keelc)
endforeach()

# Manual examples (KEEL-007, Testing Strategy §7): extracted at configure time from manual/*.md for
# waves <= KEEL_IMPLEMENTED_WAVE, then registered like any other ktest directory, under label `manual`.
if(KEEL_IMPLEMENTED_WAVE GREATER 0)
    if(NOT TARGET keel)
        message(FATAL_ERROR "KEEL_IMPLEMENTED_WAVE=${KEEL_IMPLEMENTED_WAVE} needs the keel binary for %{keel} (KEEL-050)")
    endif()
    file(GLOB _manual_pages CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/manual/*.md)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_manual_pages})
    execute_process(COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/manual/extract_examples.py
                            --manual ${PROJECT_SOURCE_DIR}/manual --out ${CMAKE_BINARY_DIR}/tests/manual
                            --max-wave ${KEEL_IMPLEMENTED_WAVE}
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "manual example extraction failed:\n${_out}")
    endif()
    keel_add_ktests(${CMAKE_BINARY_DIR}/tests/manual manual)
endif()

# Benchmarks against C (KEEL-061, bench/README.md): every Keel benchmark proves and builds, and
# prints the checksum its C counterparts print; and bench/history.json, the trend the site charts,
# is well formed. The timings themselves are `tools/ci/lane.sh bench`'s, not ctest's.
add_test(NAME bench/checksums
         COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/bench/run.py --check --keel $<TARGET_FILE:keel>)
add_test(NAME bench/history
         COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/bench/run.py --validate)
add_test(NAME bench/selfhost-history
         COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/selfhost/lexdiff.py validate
                 ${PROJECT_SOURCE_DIR}/bench/selfhost.json)
set_tests_properties(bench/checksums bench/history bench/selfhost-history PROPERTIES LABELS bench TIMEOUT 900)
