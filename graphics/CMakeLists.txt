# Spec: build. Behaviour changes go through it.

# Where the scripts several graphics libraries use are, for a test that includes them in a project of its own.
set(NGEN_GRAPHICS_CMAKE_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/cmake)

include(cmake/shaders.cmake)
# Included with the library off too, because a project calls ngen_use_material_reload with no condition.
include(material_reload/cmake/material_reload.cmake)

add_subdirectory(rhi)
add_subdirectory(rhi_vulkan)
add_subdirectory(renderer)
if (NGEN_BUILD_MATERIAL_RELOAD)
    add_subdirectory(material_reload)
endif()

# Last, because the examples link every graphics library.
if (NGEN_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
