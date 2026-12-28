# The sprite shader is compiled to SPIR-V, then embedded in the library as a byte array so the renderer reads no
# file.
set(SPRITE_SHADER_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sprite.slang)
set(SPRITE_SHADER_SPIRV ${CMAKE_CURRENT_BINARY_DIR}/shaders/sprite.spv)
set(SPRITE_SHADER_CPP ${CMAKE_CURRENT_BINARY_DIR}/shaders/sprite_shader_spirv.cpp)

ngen_compile_slang(${SPRITE_SHADER_SOURCE} ${SPRITE_SHADER_SPIRV})

add_custom_command(
    OUTPUT  ${SPRITE_SHADER_CPP}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${SPRITE_SHADER_SPIRV} -DOUTPUT=${SPRITE_SHADER_CPP}
            -DSYMBOL=kSpriteShaderSpirv -P ${PROJECT_SOURCE_DIR}/cmake/embed_binary.cmake
    DEPENDS ${SPRITE_SHADER_SPIRV} ${PROJECT_SOURCE_DIR}/cmake/embed_binary.cmake
    COMMENT "Embedding sprite.spv"
    VERBATIM
)

add_library(ngen_renderer STATIC
    source/configuration.cpp
    source/frame_group.cpp
    source/device_resources.cpp
    source/frame_constants.cpp
    source/frame_steps.cpp
    source/frame_uniforms.cpp
    source/lighting.cpp
    source/material.cpp
    source/parameter_storage.cpp
    source/render_graph.cpp
    source/renderer.cpp
    source/sprite_path.cpp
    source/vertex_input.cpp
    ${SPRITE_SHADER_CPP}
)
add_library(ngen::renderer ALIAS ngen_renderer)

target_include_directories(ngen_renderer PUBLIC include)
target_link_libraries(ngen_renderer PUBLIC ngen::rhi)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
