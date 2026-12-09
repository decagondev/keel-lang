keel_add_library(own
    SOURCES      src/own.cpp src/moves.cpp src/borrows.cpp src/aliasing.cpp src/drops.cpp src/dropcheck.cpp
    PRIVATE_DEPS hir diag)
