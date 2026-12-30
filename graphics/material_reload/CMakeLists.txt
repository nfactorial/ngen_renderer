# Spec: material-reload. Behaviour changes go through it.

add_library(ngen_material_reload STATIC
    source/material_compiler.cpp
    source/material_reloader.cpp
)
add_library(ngen::material_reload ALIAS ngen_material_reload)

target_include_directories(ngen_material_reload PUBLIC include)
# Slang appears only in the sources, never in the public header.
target_include_directories(ngen_material_reload SYSTEM PRIVATE ${NGEN_SLANG_INCLUDE_DIRECTORY})
target_link_libraries(ngen_material_reload
    PUBLIC
        ngen::renderer
    PRIVATE
        ${NGEN_SLANG_LIBRARY}
)
# Tells a target that links the library that it does, so that a game's reloading code is under it and is left out with the
# library.
target_compile_definitions(ngen_material_reload INTERFACE NGEN_MATERIAL_RELOAD)
# ngen's own shaders, which every material is compiled with from source, and the top project's folder, which the source
# paths of layout headers are relative to (ngen_renderer's materials.cmake).
target_compile_definitions(ngen_material_reload PRIVATE
    NGEN_MATERIAL_SHADER_DIRECTORY="${NGEN_MATERIAL_SHADER_DIRECTORY}"
    NGEN_LIGHTING_SHADER_DIRECTORY="${NGEN_LIGHTING_SHADER_DIRECTORY}"
    NGEN_PROJECT_ROOT_DIRECTORY="${CMAKE_SOURCE_DIR}"
)
# So that those folders' names are UTF-8 in the library, as Slang takes paths.
target_compile_options(ngen_material_reload PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
