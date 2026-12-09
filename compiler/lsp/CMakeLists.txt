find_package(Threads REQUIRED) # the worker that proves (keel-lsp(1) Proving)
keel_add_library(lsp
    SOURCES      src/json.cpp src/protocol.cpp src/analysis.cpp src/server.cpp
    PUBLIC_DEPS  driver
    PRIVATE_DEPS doc fmt parse lex resolve types hir proof vc diag
    EXTERNAL     Threads::Threads)

# keel(1)'s `keel lsp` (keel-lsp(1)): main.cpp, the composition root, gives the driver this server.
target_link_libraries(keel PRIVATE keel_lsp)
