# The docs site's stylesheet is embedded, so keel doc's pages need nothing else (KEEL-101).
file(READ ${PROJECT_SOURCE_DIR}/tools/site/style.css KEEL_SITE_CSS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tools/site/style.css)
configure_file(src/stylesheet.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/stylesheet.cpp @ONLY)

keel_add_library(doc
    SOURCES      src/doc.cpp ${CMAKE_CURRENT_BINARY_DIR}/stylesheet.cpp
    PUBLIC_DEPS  ast
    PRIVATE_DEPS fmt)
