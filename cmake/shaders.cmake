# Spec: renderer, example. Behaviour changes go through them.
# Compiles Slang shaders with slangc, which ships with the Vulkan SDK.
find_program(SLANGC_EXECUTABLE slangc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

# ngen_compile_slang(<source.slang> <output.spv>)
# Adds the rule that compiles a module to SPIR-V 1.3. Every module provides vertexMain and fragmentMain; the entry
# point names are kept in the SPIR-V. SPIR-V 1.3 matches the Vulkan 1.1 instance version the Vulkan backend
# requests. The caller depends on <output.spv> (a custom target, or as a source of a target).
function(ngen_compile_slang source output)
    get_filename_component(outputDirectory ${output} DIRECTORY)
    get_filename_component(name ${source} NAME)
    add_custom_command(
        OUTPUT  ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${source} -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name
                -entry vertexMain -stage vertex -entry fragmentMain -stage fragment -o ${output}
        DEPENDS ${source}
        COMMENT "Compiling ${name}"
        VERBATIM
    )
endfunction()
