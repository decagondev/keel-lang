# One subdirectory per library, in layer order (cmake/KeelLayers.cmake).
foreach(lib IN LISTS KEEL_LAYER_ORDER)
    add_subdirectory(${lib})
endforeach()
