# Spec: renderer. Behaviour changes go through it.

include(cmake/materials.cmake)

# Compiles shaders/<name>.slang to SPIR-V, then writes a C++ source that embeds it as a byte array called <symbol>, so
# the renderer reads no file. The source's path is stored in <output_variable>, for the library to compile.
function(ngen_embed_shader name symbol output_variable)
    set(source ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${name}.slang)
    set(spirv ${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}.spv)
    set(cpp ${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}_shader_spirv.cpp)

    ngen_compile_slang(${source} ${spirv})
    add_custom_command(
        OUTPUT  ${cpp}
        COMMAND ${CMAKE_COMMAND} -DINPUT=${spirv} -DOUTPUT=${cpp} -DSYMBOL=${symbol}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_binary.cmake
        DEPENDS ${spirv} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_binary.cmake
        COMMENT "Embedding ${name}.spv"
        VERBATIM
    )
    set(${output_variable} ${cpp} PARENT_SCOPE)
endfunction()

ngen_embed_shader(sprite kSpriteShaderSpirv SPRITE_SHADER_CPP)
ngen_embed_shader(tone_mapper kToneMapperShaderSpirv TONE_MAPPER_SHADER_CPP)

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
    source/tone_mapper.cpp
    source/vertex_input.cpp
    ${SPRITE_SHADER_CPP}
    ${TONE_MAPPER_SHADER_CPP}
)
add_library(ngen::renderer ALIAS ngen_renderer)

target_include_directories(ngen_renderer PUBLIC include)
target_link_libraries(ngen_renderer PUBLIC ngen::rhi)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
