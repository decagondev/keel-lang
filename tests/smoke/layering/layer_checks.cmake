cmake_minimum_required(VERSION 3.25)  # script mode has no policies set; IN_LIST needs CMP0057 (BUG-0001)
# Script-mode checks of cmake/KeelLayers.cmake (run by ctest, see tests/smoke/CMakeLists.txt).
#   -DMODE=check-table                    every edge points to an earlier layer (acyclic)
#   -DMODE=check-dep -DLIB=x -DDEP=y      fails if x may not depend on y
include(${CMAKE_CURRENT_LIST_DIR}/../../../cmake/KeelLayers.cmake)

if(MODE STREQUAL "check-table")
    keel_check_layer_table()
    message(STATUS "layer table OK: ${KEEL_LAYER_ORDER}")
elseif(MODE STREQUAL "check-dep")
    keel_check_dep(${LIB} ${DEP})
    message(STATUS "keel_${LIB} may depend on keel_${DEP}")
else()
    message(FATAL_ERROR "unknown MODE '${MODE}'")
endif()
