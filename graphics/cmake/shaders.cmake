# Spec: renderer, example. Behaviour changes go through them.
# Compiles Slang shaders with slangc, which ships with the Vulkan SDK.
find_program(SLANGC_EXECUTABLE slangc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

# ngen_compile_slang(<source.slang> <output.spv> [FRAGMENT_ENTRIES <name>...])
# Adds the rule that compiles a module to SPIR-V 1.3. Every module provides vertexMain and the fragment entries named,
# fragmentMain alone when none are; all are in the one SPIR-V, under their own names. SPIR-V 1.3 matches the Vulkan 1.1 instance version the Vulkan backend
# requests. The caller depends on <output.spv> (a custom target, or as a source of a target).
function(ngen_compile_slang source output)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "FRAGMENT_ENTRIES")
    if (DEFINED arg_UNPARSED_ARGUMENTS OR DEFINED arg_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "ngen_compile_slang(<source.slang> <output.spv> [FRAGMENT_ENTRIES <name>...])")
    endif()
    if (NOT arg_FRAGMENT_ENTRIES)
        set(arg_FRAGMENT_ENTRIES fragmentMain)
    endif()
    set(entries -entry vertexMain -stage vertex)
    foreach (entry IN LISTS arg_FRAGMENT_ENTRIES)
        list(APPEND entries -entry ${entry} -stage fragment)
    endforeach()

    get_filename_component(outputDirectory ${output} DIRECTORY)
    get_filename_component(name ${source} NAME)
    add_custom_command(
        OUTPUT  ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${source} -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name
                ${entries} -o ${output}
        DEPENDS ${source}
        COMMENT "Compiling ${name}"
        VERBATIM
    )
endfunction()
