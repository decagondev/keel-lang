keel_add_tests(support unit SOURCES
    support/id_test.cpp support/arena_test.cpp support/interner_test.cpp
    support/span_test.cpp support/source_map_test.cpp support/result_test.cpp
    support/thread_pool_test.cpp support/sha256_test.cpp)
keel_add_tests(diag unit SOURCES
    diag/codes_test.cpp diag/sink_test.cpp diag/json_test.cpp diag/human_test.cpp diag/sarif_test.cpp
    TEST_LIBS keel_support nlohmann_json::nlohmann_json)
keel_add_tests(lex unit SOURCES lex/lex_test.cpp lex/newline_test.cpp)
target_compile_definitions(keel_unit_lex PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
keel_add_tests(parse unit SOURCES parse/parse_test.cpp)
target_compile_definitions(keel_unit_parse PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
keel_add_tests(fmt unit SOURCES fmt/fmt_test.cpp TEST_LIBS keel_parse)
keel_add_tests(resolve unit SOURCES resolve/resolve_test.cpp TEST_LIBS keel_parse)
target_compile_definitions(keel_unit_resolve PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
keel_add_tests(types unit SOURCES types/types_test.cpp TEST_LIBS keel_parse keel_resolve)
target_compile_definitions(keel_unit_types PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
keel_add_tests(hir unit SOURCES hir/hir_test.cpp)
keel_add_tests(own unit SOURCES own/own_test.cpp TEST_LIBS keel_parse keel_resolve keel_types)
target_compile_definitions(keel_unit_own PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
keel_add_tests(driver unit SOURCES driver/driver_test.cpp driver/pipeline_test.cpp
    driver/errors_entry_test.cpp driver/manifest_test.cpp driver/project_test.cpp driver/guide_test.cpp)
target_include_directories(keel_unit_driver PRIVATE ${PROJECT_SOURCE_DIR}/compiler/driver/src) # errors_manual.h
target_compile_definitions(keel_unit_driver PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
keel_add_tests(logic unit SOURCES logic/logic_test.cpp)
keel_add_tests(smt unit SOURCES smt/smt_test.cpp TEST_LIBS Z3::libz3)
keel_add_tests(erase unit SOURCES erase/erase_test.cpp TEST_LIBS keel_parse keel_resolve keel_types)
keel_add_tests(cgen unit SOURCES cgen/cgen_test.cpp TEST_LIBS keel_parse keel_resolve keel_types keel_erase)
keel_add_tests(vc unit SOURCES vc/vc_test.cpp TEST_LIBS keel_parse keel_resolve keel_types)
keel_add_tests(proof unit SOURCES proof/proof_test.cpp TEST_LIBS keel_vc keel_smt)
keel_add_tests(lsp unit SOURCES lsp/lsp_test.cpp)
