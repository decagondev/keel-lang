keel_add_library(diag
    SOURCES     src/diag.cpp src/text.cpp src/json.cpp src/human.cpp src/sarif.cpp
    PUBLIC_DEPS support)  # keel/diag.h includes keel/support.h (Span, SourceMap)
