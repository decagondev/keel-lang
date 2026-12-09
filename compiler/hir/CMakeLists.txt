keel_add_library(hir
    SOURCES      src/hir.cpp src/validate.cpp src/runnable.cpp src/asm.cpp src/layout.cpp
    PUBLIC_DEPS  ast)
