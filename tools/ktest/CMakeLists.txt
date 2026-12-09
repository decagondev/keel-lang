# ktest(1): the repository's directive-driven test runner (KEEL-005). Not part of the compiler.
find_package(Threads REQUIRED)
add_executable(ktest ktest.cpp)
target_link_libraries(ktest PRIVATE nlohmann_json::nlohmann_json Threads::Threads keel_warnings)
