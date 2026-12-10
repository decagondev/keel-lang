# Small programs that tests drive through ktest substitutions (%{name}).
add_executable(keel_parsedump parsedump.cpp) # %{parsedump}: groupings (PARSE-008) and `keel fmt`'s layout until KEEL-100
target_link_libraries(keel_parsedump PRIVATE keel_parse keel_fmt keel_warnings)
add_executable(keel_resolvedump resolvedump.cpp) # %{resolvedump}: `keel check --dump-names` until KEEL-050
target_link_libraries(keel_resolvedump PRIVATE keel_parse keel_resolve keel_warnings)
add_executable(keel_checkdump checkdump.cpp) # %{checkdump}: expression types and modes, and the HIR validator smoke test
target_link_libraries(keel_checkdump PRIVATE keel_parse keel_resolve keel_types keel_warnings)
add_executable(keel_cgendump cgendump.cpp) # %{cgendump}: C for a program that checks, unproven (codegen ahead of the prover)
target_link_libraries(keel_cgendump PRIVATE keel_parse keel_resolve keel_types keel_erase keel_cgen keel_warnings)
add_executable(keel_lexdump lexdump.cpp) # %{lexdump}: the C++ lexer's whole output, keelc/'s reference (KEEL-111)
target_link_libraries(keel_lexdump PRIVATE keel_lex keel_warnings)
add_executable(keel_namedump namedump.cpp) # %{namedump}: the C++ resolver's definitions, uses and diagnostics, keelc resolve's reference (KEEL-113)
target_link_libraries(keel_namedump PRIVATE keel_resolve keel_parse keel_warnings)
add_executable(keel_typedump typedump.cpp) # %{typedump}: the C++ checker's types, modes and diagnostics, keelc check's reference (KEEL-136)
target_link_libraries(keel_typedump PRIVATE keel_types keel_resolve keel_parse keel_warnings)
add_executable(keel_owndump owndump.cpp) # %{owndump}: the spans of the C++ KIR (and its ownership diagnostics), keelc own's reference (KEEL-137)
target_link_libraries(keel_owndump PRIVATE keel_own keel_types keel_resolve keel_parse keel_warnings)
add_executable(keel_frontdump frontdump.cpp) # %{frontdump}: the C++ front end's tree and diagnostics, keelc parse's reference (KEEL-112)
target_link_libraries(keel_frontdump PRIVATE keel_parse keel_warnings)
