# Fuzz targets (KEEL-009, Testing Strategy §8). Each target is built twice over:
#   KEEL_FUZZ=ON (fuzz preset): a libFuzzer binary, run by `tools/ci/lane.sh fuzz <target>`.
#   otherwise: the same source + standalone_main.cpp, and ctest replays corpus/ and regressions/
#              through it as `fuzz_replay_<target>` (FUZZ-001), in every preset, on every PR.
function(keel_add_fuzzer target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "LIBS")
    set(dir ${CMAKE_CURRENT_SOURCE_DIR}/${target})
    set(exe fuzz_${target})
    if(KEEL_FUZZ)
        add_executable(${exe} ${dir}/fuzz_${target}.cpp)
        target_link_options(${exe} PRIVATE -fsanitize=fuzzer)
    else()
        add_executable(${exe} ${dir}/fuzz_${target}.cpp ${CMAKE_CURRENT_SOURCE_DIR}/standalone_main.cpp)
        add_test(NAME fuzz_replay_${target} COMMAND ${exe} ${dir}/corpus ${dir}/regressions)
        set_tests_properties(fuzz_replay_${target} PROPERTIES LABELS smoke)
    endif()
    target_link_libraries(${exe} PRIVATE ${arg_LIBS} keel_warnings)
    target_include_directories(${exe} PRIVATE ${PROJECT_SOURCE_DIR}/tests/harness) # shared oracles
endfunction()

keel_add_fuzzer(source_map LIBS keel_support)                   # template target: copy this one
keel_add_fuzzer(diag_render LIBS keel_diag nlohmann_json::nlohmann_json)
keel_add_fuzzer(lex LIBS keel_lex)                              # LEX-001, 002, 003 (KEEL-010)
keel_add_fuzzer(parse LIBS keel_parse keel_fmt) # PARSE-001 to 004 (KEEL-012, KEEL-014)
