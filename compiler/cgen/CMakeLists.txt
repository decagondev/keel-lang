# The runtime shim is embedded in the compiler (keel/cgen.h runtime_header/runtime_source).
file(READ ${PROJECT_SOURCE_DIR}/rt/keel_rt.h KEEL_RT_H)
file(READ ${PROJECT_SOURCE_DIR}/rt/keel_rt.c KEEL_RT_C)
file(READ ${PROJECT_SOURCE_DIR}/rt/keel_rt_free.c KEEL_RT_FREE_C)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/rt/keel_rt.h ${PROJECT_SOURCE_DIR}/rt/keel_rt.c
    ${PROJECT_SOURCE_DIR}/rt/keel_rt_free.c)
configure_file(src/runtime.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/runtime.cpp @ONLY)

keel_add_library(cgen
    SOURCES      src/cgen.cpp ${CMAKE_CURRENT_BINARY_DIR}/runtime.cpp
    PUBLIC_DEPS  hir)
