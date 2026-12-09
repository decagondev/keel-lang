# Probe project for BUG-0003: FindZ3 must report the version of a Z3 found through its own
# CMake config package (Homebrew, source installs), not lose it.
cmake_minimum_required(VERSION 3.25)
project(keel_z3config_probe LANGUAGES CXX)
list(APPEND CMAKE_MODULE_PATH ${KEEL_SOURCE_DIR}/cmake)
find_package(Z3 4.13 REQUIRED)
message(STATUS "probe: Z3_VERSION=${Z3_VERSION} target=$<TARGET_EXISTS:Z3::libz3>")
if(NOT TARGET Z3::libz3)
    message(FATAL_ERROR "probe: Z3::libz3 missing")
endif()
