# Toolchain checks and the two interface targets every Keel target links.

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 11)
    message(FATAL_ERROR "Keel needs GCC >= 11 (found ${CMAKE_CXX_COMPILER_VERSION})")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 14)
    message(FATAL_ERROR "Keel needs Clang >= 14 (found ${CMAKE_CXX_COMPILER_VERSION})")
elseif(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "Keel supports GCC and Clang only (found ${CMAKE_CXX_COMPILER_ID})")
endif()

# keel_warnings: for every target, including tests.
add_library(keel_warnings INTERFACE)
target_compile_options(keel_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wswitch-enum -Wshadow -Wconversion -Wsign-conversion
    -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wformat=2
    # GCC's -Wnull-dereference depends on the optimizer and fires inside libstdc++ at -O3 (BUG-0004).
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wnull-dereference>
    $<$<BOOL:${KEEL_WARNINGS_AS_ERRORS}>:-Werror>)

# keel_core_options: compiler libraries only (ADR-0010).
add_library(keel_core_options INTERFACE)
target_compile_options(keel_core_options INTERFACE -fno-exceptions -fno-rtti)
target_compile_definitions(keel_core_options INTERFACE KEEL_ASSERTIONS=$<BOOL:${KEEL_ASSERTIONS}>)

# Instrumentation applies to everything, so sanitizer and coverage runtimes link consistently.
if(KEEL_SANITIZE)
    add_compile_options(-fsanitize=${KEEL_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=${KEEL_SANITIZE})
    if(KEEL_SANITIZE MATCHES "undefined")
        # UBSan's vptr check needs typeinfo, which -fno-rtti libraries (ADR-0010) do not have:
        # RTTI-enabled tests calling their virtual functions would fail to link (BUG-0006).
        add_compile_options(-fno-sanitize=vptr)
        add_link_options(-fno-sanitize=vptr)
    endif()
endif()
if(KEEL_FUZZ)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "KEEL_FUZZ needs Clang (libFuzzer); use the `fuzz` preset")
    endif()
    add_compile_options(-fsanitize=fuzzer-no-link) # coverage feedback from every library, not just targets
endif()
if(KEEL_COVERAGE)
    add_compile_options(--coverage -O0)
    add_link_options(--coverage)
endif()
