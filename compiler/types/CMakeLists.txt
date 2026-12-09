keel_add_library(types
    SOURCES      src/types.cpp src/modes.cpp src/lower.cpp src/exhaust.cpp
    PUBLIC_DEPS  resolve hir)
