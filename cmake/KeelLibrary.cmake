# keel_add_library(): the only way to define a compiler library (docs/06-engineering-standards.md §3).
#
#   keel_add_library(<name>
#       SOURCES       src/<name>.cpp ...
#       PUBLIC_DEPS   <libs whose headers keel/<name>.h includes>
#       PRIVATE_DEPS  <libs used only by the implementation>
#       EXTERNAL      <imported targets, linked privately, e.g. Z3::libz3>)
#
# Creates static library keel_<name> (alias keel::<name>) whose ONLY public include directory is
# compiler/<name>/include, and rejects any dependency the layer diagram does not allow.
include(KeelLayers)
keel_check_layer_table()

function(keel_add_library name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;PUBLIC_DEPS;PRIVATE_DEPS;EXTERNAL")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "keel_add_library(${name}): unknown arguments ${arg_UNPARSED_ARGUMENTS}")
    endif()
    foreach(dep IN LISTS arg_PUBLIC_DEPS arg_PRIVATE_DEPS)
        keel_check_dep(${name} ${dep})
    endforeach()

    list(TRANSFORM arg_PUBLIC_DEPS PREPEND keel_)
    list(TRANSFORM arg_PRIVATE_DEPS PREPEND keel_)
    add_library(keel_${name} STATIC ${arg_SOURCES})
    add_library(keel::${name} ALIAS keel_${name})
    target_include_directories(keel_${name}
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(keel_${name}
        PUBLIC  ${arg_PUBLIC_DEPS}
        PRIVATE ${arg_PRIVATE_DEPS} ${arg_EXTERNAL} keel_warnings keel_core_options)
    set_property(GLOBAL APPEND PROPERTY KEEL_LIBRARIES keel_${name})
endfunction()
