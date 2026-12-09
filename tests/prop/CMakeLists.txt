keel_add_tests(support prop SOURCES support/support_laws.cpp)
keel_add_tests(diag prop SOURCES diag/diag_laws.cpp TEST_LIBS keel_support nlohmann_json::nlohmann_json)
keel_add_tests(lex prop SOURCES lex/lex_laws.cpp lex/nl_laws.cpp)
keel_add_tests(parse prop SOURCES parse/parse_laws.cpp parse/prec_laws.cpp parse/roundtrip_laws.cpp parse/recovery_laws.cpp
    parse/fmt_laws.cpp
    TEST_LIBS keel_fmt)
keel_add_tests(resolve prop SOURCES resolve/resolve_laws.cpp TEST_LIBS keel_parse keel_fmt)
keel_add_tests(types prop SOURCES types/types_laws.cpp types/exhaust_laws.cpp
    TEST_LIBS keel_parse keel_resolve keel_erase keel_own)
target_include_directories(keel_prop_types PRIVATE ${PROJECT_SOURCE_DIR}/compiler/types/src) # exhaust.h
keel_add_tests(driver prop SOURCES driver/driver_laws.cpp driver/manifest_laws.cpp
    TEST_LIBS keel_resolve)
target_compile_definitions(keel_prop_driver PRIVATE KEEL_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_include_directories(keel_prop_driver PRIVATE ${PROJECT_SOURCE_DIR}/compiler/driver/src) # manifest.h
keel_add_tests(logic prop SOURCES logic/logic_laws.cpp)
keel_add_tests(smt prop SOURCES smt/smt_laws.cpp TEST_LIBS Z3::libz3)
keel_add_tests(own prop SOURCES own/own_laws.cpp own/drop_laws.cpp
    TEST_LIBS keel_parse keel_resolve keel_types keel_erase)
keel_add_tests(lsp prop SOURCES lsp/lsp_laws.cpp)
