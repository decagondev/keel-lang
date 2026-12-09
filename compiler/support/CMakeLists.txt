find_package(Threads REQUIRED) # ThreadPool (KEEL-035)
keel_add_library(support
    SOURCES src/support.cpp src/arena.cpp src/interner.cpp src/source_map.cpp src/thread_pool.cpp src/sha256.cpp
    EXTERNAL Threads::Threads)
# support.h's KEEL_ASSERT reads KEEL_ASSERTIONS, so every consumer must see the same value as the
# library (otherwise inline functions differ between TUs: an ODR violation). BUG-0012.
target_compile_definitions(keel_support PUBLIC KEEL_ASSERTIONS=$<BOOL:${KEEL_ASSERTIONS}>)
