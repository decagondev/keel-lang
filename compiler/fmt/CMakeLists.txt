keel_add_library(fmt
    SOURCES      src/fmt.cpp
    PUBLIC_DEPS  ast
    PRIVATE_DEPS parse lex diag)
