# ---- LAYER-001: the layer table is acyclic and every edge points down.
add_test(NAME layer_table_is_acyclic
    COMMAND ${CMAKE_COMMAND} -DMODE=check-table -P ${CMAKE_CURRENT_SOURCE_DIR}/layering/layer_checks.cmake)

# ---- LAYER-003: linking a library that is not reachable in the diagram is rejected at configure time.
add_test(NAME layer_rejects_disallowed_dep
    COMMAND ${CMAKE_COMMAND} -DMODE=check-dep -DLIB=lex -DDEP=proof -P ${CMAKE_CURRENT_SOURCE_DIR}/layering/layer_checks.cmake)
set_tests_properties(layer_rejects_disallowed_dep PROPERTIES
    PASS_REGULAR_EXPRESSION "keel_lex may not depend on keel_proof")

add_test(NAME layer_accepts_transitive_dep
    COMMAND ${CMAKE_COMMAND} -DMODE=check-dep -DLIB=parse -DDEP=support -P ${CMAKE_CURRENT_SOURCE_DIR}/layering/layer_checks.cmake)

# ---- LAYER-002: an upward #include does not compile, and it fails because the header is not visible.
# The probe is compiled with exactly keel_lex's own include path and link set (not as a consumer of
# keel_lex), so even a raw target_link_libraries(keel_lex ... keel_proof) that bypasses
# keel_add_library makes this test fail.
add_library(keel_layering_upward OBJECT EXCLUDE_FROM_ALL layering/upward_include.cpp)
target_include_directories(keel_layering_upward PRIVATE $<TARGET_PROPERTY:keel_lex,INCLUDE_DIRECTORIES>)
target_link_libraries(keel_layering_upward PRIVATE $<TARGET_PROPERTY:keel_lex,LINK_LIBRARIES>)
add_test(NAME layer_upward_include_fails
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target keel_layering_upward)
set_tests_properties(layer_upward_include_fails PROPERTIES
    PASS_REGULAR_EXPRESSION "keel/proof\\.h'?:? (No such file|file not found)")

# ---- Positive control: every public header is self-contained and all of them coexist in one TU.
get_property(_keel_libs GLOBAL PROPERTY KEEL_LIBRARIES)
add_executable(keel_layering_all_headers layering/all_headers.cpp)
target_link_libraries(keel_layering_all_headers PRIVATE ${_keel_libs} keel_warnings)
add_test(NAME layer_all_headers_compile COMMAND keel_layering_all_headers)

set_tests_properties(layer_table_is_acyclic layer_rejects_disallowed_dep layer_accepts_transitive_dep
    layer_upward_include_fails layer_all_headers_compile PROPERTIES LABELS smoke)

# ---- Z3 links and runs, and is the version configure reported (ADR-0012).
add_executable(keel_z3_version z3_version.cpp)
target_link_libraries(keel_z3_version PRIVATE Z3::libz3 keel_warnings)
add_test(NAME z3_runs_and_matches_configure COMMAND keel_z3_version)
set_tests_properties(z3_runs_and_matches_configure PROPERTIES
    LABELS smoke PASS_REGULAR_EXPRESSION "^z3 ${Z3_VERSION}\n$")

# ---- CI-001..005: the workflow's guardrails (gate covers every job, logic lives in lane.sh, ...).
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME ci_workflow_guardrails
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/ci/check_workflow.py ${PROJECT_SOURCE_DIR})
set_tests_properties(ci_workflow_guardrails PROPERTIES LABELS smoke SKIP_RETURN_CODE 77)

# ---- The merge gate itself: ci-ok passes only when every job succeeded.
add_test(NAME ci_gate_blocks_unless_all_green
    COMMAND ${CMAKE_COMMAND} -E env bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/check_gate.sh ${PROJECT_SOURCE_DIR})
set_tests_properties(ci_gate_blocks_unless_all_green PROPERTIES LABELS smoke)

# ---- BUG-0003: a Z3 found via its CMake config package (how Homebrew installs it) keeps its version.
set(_fake ${CMAKE_CURRENT_BINARY_DIR}/fake-z3-prefix/lib/cmake/z3)
file(WRITE ${_fake}/Z3Config.cmake
    "add_library(z3::libz3 SHARED IMPORTED)\n"
    "set_target_properties(z3::libz3 PROPERTIES IMPORTED_LOCATION \"${Z3_LIBRARY}\" INTERFACE_INCLUDE_DIRECTORIES \"${Z3_INCLUDE_DIR}\")\n")
file(WRITE ${_fake}/Z3ConfigVersion.cmake "set(PACKAGE_VERSION 4.99.0)\nset(PACKAGE_VERSION_COMPATIBLE TRUE)\n")
add_test(NAME z3_found_via_config_package
    COMMAND ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_SOURCE_DIR}/z3config -B ${CMAKE_CURRENT_BINARY_DIR}/z3config-probe
            -G ${CMAKE_GENERATOR} -DKEEL_SOURCE_DIR=${PROJECT_SOURCE_DIR}
            -DCMAKE_PREFIX_PATH=${CMAKE_CURRENT_BINARY_DIR}/fake-z3-prefix -UZ3_ROOT)
set_tests_properties(z3_found_via_config_package PROPERTIES
    LABELS smoke PASS_REGULAR_EXPRESSION "probe: Z3_VERSION=4\\.99\\.0" ENVIRONMENT "Z3_ROOT=")

# ---- SUP-010 / ADR-0010: no compiler library throws, catches or carries RTTI (checked on object code).
get_property(_keel_libs GLOBAL PROPERTY KEEL_LIBRARIES)
foreach(lib IN LISTS _keel_libs)
    add_test(NAME core_no_exceptions_rtti_${lib}
        COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DARCHIVE=$<TARGET_FILE:${lib}>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/core/check_no_exceptions_rtti.cmake)
    set_tests_properties(core_no_exceptions_rtti_${lib} PROPERTIES LABELS smoke)
endforeach()

# ---- KEEL_ASSERT / KEEL_UNREACHABLE abort with the documented message (architecture/01 §1.1).
add_executable(keel_assert_probe core/assert_probe.cpp)
target_link_libraries(keel_assert_probe PRIVATE keel_support keel_warnings keel_core_options)
set(_abort ${CMAKE_CURRENT_SOURCE_DIR}/core/expect_abort.cmake)
# Test names may not contain `;` (CMake splits on it; see check_test_names.py).
add_test(NAME core_test_names_have_no_semicolon COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/core/check_test_names.py ${PROJECT_SOURCE_DIR})
set_tests_properties(core_test_names_have_no_semicolon PROPERTIES LABELS smoke)
add_test(NAME core_unreachable_aborts COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:keel_assert_probe>
    -DARG=unreachable "-DEXPECT=assert_probe\\.cpp:[0-9]+: assertion failed: unreachable: probe unreachable" -P ${_abort})
if(KEEL_ASSERTIONS)
    add_test(NAME core_assert_aborts COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:keel_assert_probe>
        -DARG=assert "-DEXPECT=assert_probe\\.cpp:[0-9]+: assertion failed: argc == 99: probe message" -P ${_abort})
else()
    add_test(NAME core_assert_aborts COMMAND keel_assert_probe assert) # compiled out: exits 0
endif()
set_tests_properties(core_unreachable_aborts core_assert_aborts PROPERTIES LABELS smoke)

# ---- Diagnostics (KEEL-004): schema validation and code table vs manual. Golden output: tests/regress/diag.
add_executable(keel_diag_fixture diag/diag_fixture.cpp)
target_link_libraries(keel_diag_fixture PRIVATE keel_diag keel_support keel_warnings)
add_test(NAME diag_json_matches_schema COMMAND sh -c
    "$<TARGET_FILE:keel_diag_fixture> json | ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/diag/check_schema.py ${PROJECT_SOURCE_DIR}")
add_test(NAME diag_random_bytes_match_schema COMMAND sh -c
    "for s in 1 2 3 4 5 6 7 8; do $<TARGET_FILE:keel_diag_fixture> random $s 400 | ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/diag/check_schema.py ${PROJECT_SOURCE_DIR} || exit $?; done")
add_test(NAME diag_code_table_matches_manual COMMAND sh -c
    "$<TARGET_FILE:keel_diag_fixture> codes | ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/diag/check_codes.py ${PROJECT_SOURCE_DIR}")
set_tests_properties(diag_json_matches_schema diag_random_bytes_match_schema diag_code_table_matches_manual
    PROPERTIES LABELS smoke)
set_tests_properties(diag_json_matches_schema diag_random_bytes_match_schema PROPERTIES SKIP_RETURN_CODE 77)
# KEEL-104: SARIF logs validate against the OASIS SARIF 2.1.0 schema (vendored), and every rule's
# helpUri is an anchor of keel-errors(7) as the site builds it.
add_test(NAME diag_sarif_matches_schema COMMAND sh -c
    "$<TARGET_FILE:keel_diag_fixture> sarif | ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/diag/check_sarif.py ${PROJECT_SOURCE_DIR}")
add_test(NAME diag_sarif_random_bytes_match_schema COMMAND sh -c
    "for s in 1 2 3 4 5 6 7 8; do $<TARGET_FILE:keel_diag_fixture> sarif-random $s 200 | ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/diag/check_sarif.py ${PROJECT_SOURCE_DIR} || exit $?; done")
add_test(NAME diag_sarif_rules_link_to_manual COMMAND sh -c
    "$<TARGET_FILE:keel_diag_fixture> sarif-codes | ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/diag/check_sarif.py ${PROJECT_SOURCE_DIR} --anchors")
set_tests_properties(diag_sarif_matches_schema diag_sarif_random_bytes_match_schema
    diag_sarif_rules_link_to_manual PROPERTIES LABELS smoke SKIP_RETURN_CODE 77)

# ---- Lexer (KEEL-010): every ```keel block in the manual lexes as tagged. Golden output: tests/regress/lex.
add_test(NAME lex_manual_examples COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/lex/check_manual_lexes.py
    ${PROJECT_SOURCE_DIR}/manual $<TARGET_FILE:keel>)
# Newline rule (KEEL-011): one implementation (NL-002), and the manual's examples obey it (NL-003).
add_test(NAME lex_nl_before_only_in_lex COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/lex/check_nl_before.py
    ${PROJECT_SOURCE_DIR})
add_test(NAME lex_manual_newlines COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/lex/check_manual_newlines.py
    ${PROJECT_SOURCE_DIR}/manual $<TARGET_FILE:keel>)
set_tests_properties(lex_manual_examples lex_nl_before_only_in_lex lex_manual_newlines PROPERTIES LABELS smoke)

# ---- Parser (KEEL-012): every manual example tagged W1 is a program that parses (PARSE-005).
add_test(NAME parse_manual_examples COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/parse/check_manual_parses.py
    ${PROJECT_SOURCE_DIR}/manual $<TARGET_FILE:keel>)
set_tests_properties(parse_manual_examples PROPERTIES LABELS smoke)

# ---- ktest(1) self-test (KEEL-005): an independent Python checker judges ktest's verdicts on fixtures,
# so a broken ktest cannot approve itself.
add_test(NAME ktest_self_test COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/ktest/check_ktest.py
    $<TARGET_FILE:ktest> ${CMAKE_CURRENT_SOURCE_DIR}/ktest/fixtures)
set_tests_properties(ktest_self_test PROPERTIES LABELS smoke)

# ---- LEDGER-001..006 (KEEL-006): the real Assurance Ledger agrees with the real code and test names.
# The checker's own negative fixtures are ktest files in ledger/ (registered automatically).
add_test(NAME ledger_is_consistent COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/ledger/check_ledger.py
    --ledger ${PROJECT_SOURCE_DIR}/living/ASSURANCE_LEDGER.md --laws-dir ${PROJECT_SOURCE_DIR}/tests/prop
    --build-dir ${CMAKE_BINARY_DIR} --ctest ${CMAKE_CTEST_COMMAND})
set_tests_properties(ledger_is_consistent PROPERTIES LABELS smoke)

# ---- Fuzzing (KEEL-019): seeds and dictionaries are generated from the repository's own Keel
# text, so they never go stale (FUZZ-003), and nightly crashes are filed as issues (FUZZ-002).
add_test(NAME fuzz_seeds_are_current COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/fuzz/seed_corpus.py --check)
set_tests_properties(fuzz_seeds_are_current PROPERTIES LABELS smoke)
add_test(NAME fuzz_crash_filing COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/check_crash_filing.py
    ${PROJECT_SOURCE_DIR}/tools/ci/file_fuzz_crash.py)
set_tests_properties(fuzz_crash_filing PROPERTIES LABELS smoke)

# ---- HIR (KEEL-023): every accepted input in the repository lowers to valid HIR (HIR-001).
add_test(NAME hir_validates_every_accepted_input COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/types/check_hir.py ${PROJECT_SOURCE_DIR} $<TARGET_FILE:keel_checkdump>)
set_tests_properties(hir_validates_every_accepted_input PROPERTIES LABELS smoke)

# ---- keel(1) (KEEL-050): the binary matches its page; `keel --version` runs in CI (KEEL-002).
add_test(NAME keel_cli_matches_manual COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/driver/check_cli.py
    $<TARGET_FILE:keel> $<TARGET_FILE:keel_z3_version> ${PROJECT_SOURCE_DIR}/manual)
set_tests_properties(keel_cli_matches_manual PROPERTIES LABELS smoke)

# KEEL-100: the repo is fmt-clean (keel-fmt(1)): std, examples, run, must_pass and the manual's
# tested examples.
add_test(NAME keel_fmt_repo_is_clean COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/fmt/check_repo_fmt.py $<TARGET_FILE:keel> ${PROJECT_SOURCE_DIR})
set_tests_properties(keel_fmt_repo_is_clean PROPERTIES LABELS smoke)

# KEEL-102: the VS Code sample extension declares `.kl` files and runs `keel lsp` (keel-lsp(1)).
add_test(NAME vscode_extension_matches_manual COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/editors/check_vscode.py ${PROJECT_SOURCE_DIR})
set_tests_properties(vscode_extension_matches_manual PROPERTIES LABELS smoke)
