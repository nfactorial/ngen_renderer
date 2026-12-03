# The sprite shader is compiled to SPIR-V 1.3 with both entry points (vertexMain, fragmentMain) kept by name, then
# embedded in the library as a byte array so the renderer reads no file. slangc ships with the Vulkan SDK.
find_program(SLANGC_EXECUTABLE slangc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

set(SPRITE_SHADER_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sprite.slang)
set(SPRITE_SHADER_SPIRV ${CMAKE_CURRENT_BINARY_DIR}/shaders/sprite.spv)
set(SPRITE_SHADER_CPP ${CMAKE_CURRENT_BINARY_DIR}/shaders/sprite_shader_spirv.cpp)

add_custom_command(
    OUTPUT  ${SPRITE_SHADER_SPIRV}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/shaders
    COMMAND ${SLANGC_EXECUTABLE} ${SPRITE_SHADER_SOURCE} -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name
            -entry vertexMain -stage vertex -entry fragmentMain -stage fragment -o ${SPRITE_SHADER_SPIRV}
    DEPENDS ${SPRITE_SHADER_SOURCE}
    COMMENT "Compiling sprite.slang"
    VERBATIM
)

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
    source/render_graph.cpp
    source/renderer.cpp
    source/sprite_path.cpp
    ${SPRITE_SHADER_CPP}
)
add_library(ngen::renderer ALIAS ngen_renderer)

target_include_directories(ngen_renderer PUBLIC include)
target_link_libraries(ngen_renderer PUBLIC ngen::rhi)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
