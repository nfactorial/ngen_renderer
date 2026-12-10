# Spec: material. Behaviour changes go through it.
#
# Builds materials: a material and its shading model linked with ngen's forward shader into one SPIR-V. Needs
# SLANGC_EXECUTABLE (cmake/shaders.cmake). The function is global once this file is included, so a project that adds
# ngen with add_subdirectory can call it; it finds ngen's shaders through this file's own folder, not the caller's.

# ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)
# Adds the rules that build <file.spv>, SPIR-V 1.3 holding vertexMain and fragmentMain. MODEL names a built-in shading
# model, or gives a game's shading model module by path. Relative source paths are from the current source folder, and
# a relative OUTPUT from the current binary folder. The caller depends on <file.spv> (a custom target, or as a source
# of a target).
#
# lighting.slang, shading.slang, the model and the material are each compiled on their own to a .slang-module, then linked with
# forward.slang: given to one slangc call as sources they form one unit, and their declarations conflict. Each
# material keeps its own copies of the modules beside its output, so no two materials share a rule for one file. A
# material that exports no Material, or one for another model's interface, fails at the link.
function(ngen_compile_material material)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "MODEL;OUTPUT" "")
    if (NOT arg_MODEL OR NOT arg_OUTPUT OR DEFINED arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)")
    endif()

    cmake_path(SET shaderDirectory NORMALIZE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../ngen_renderer/shaders/material")
    cmake_path(SET lightingDirectory NORMALIZE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../ngen_renderer/shaders/lighting")
    set(lighting ${lightingDirectory}/lighting.slang)
    set(shading ${shaderDirectory}/shading.slang)
    set(forward ${shaderDirectory}/forward.slang)

    cmake_path(ABSOLUTE_PATH material BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
    if (arg_MODEL STREQUAL "unlit" OR arg_MODEL STREQUAL "standard")
        set(model ${shaderDirectory}/${arg_MODEL}.slang)
    else()
        cmake_path(ABSOLUTE_PATH arg_MODEL BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE
                   OUTPUT_VARIABLE model)
    endif()
    cmake_path(ABSOLUTE_PATH arg_OUTPUT BASE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR} NORMALIZE OUTPUT_VARIABLE output)

    cmake_path(GET model PARENT_PATH modelDirectory)
    cmake_path(GET model STEM modelName)
    cmake_path(GET material STEM materialName)
    cmake_path(GET output PARENT_PATH outputDirectory)
    cmake_path(GET output FILENAME outputName)

    set(moduleDirectory ${output}.modules)
    set(lightingModule ${moduleDirectory}/lighting.slang-module)
    set(shadingModule ${moduleDirectory}/shading.slang-module)
    set(modelModule ${moduleDirectory}/${modelName}.slang-module)
    set(materialModule ${moduleDirectory}/${materialName}.slang-module)
    # A game's model is imported by name, so its folder is on the import path beside ngen's.
    set(importPath -I ${shaderDirectory} -I ${lightingDirectory} -I ${modelDirectory})

    add_custom_command(
        OUTPUT  ${lightingModule}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${moduleDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${lighting} ${importPath} -o ${lightingModule}
        DEPENDS ${lighting}
        COMMENT "Compiling lighting.slang for ${outputName}"
        VERBATIM
    )
    add_custom_command(
        OUTPUT  ${shadingModule}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${moduleDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${shading} ${importPath} -o ${shadingModule}
        DEPENDS ${shading} ${lighting}
        COMMENT "Compiling shading.slang for ${outputName}"
        VERBATIM
    )
    # A module that imports another compiles that one's source too, so it depends on it.
    add_custom_command(
        OUTPUT  ${modelModule}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${moduleDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${model} ${importPath} -o ${modelModule}
        DEPENDS ${model} ${shading} ${lighting}
        COMMENT "Compiling ${modelName}.slang for ${outputName}"
        VERBATIM
    )
    add_custom_command(
        OUTPUT  ${materialModule}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${moduleDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${material} ${importPath} -o ${materialModule}
        DEPENDS ${material} ${model} ${shading} ${lighting}
        COMMENT "Compiling ${materialName}.slang for ${outputName}"
        VERBATIM
    )
    add_custom_command(
        OUTPUT  ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${forward} ${lightingModule} ${shadingModule} ${modelModule} ${materialModule} ${importPath}
                -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name
                -entry vertexMain -stage vertex -entry fragmentMain -stage fragment -o ${output}
        DEPENDS ${forward} ${lightingModule} ${shadingModule} ${modelModule} ${materialModule}
        COMMENT "Linking material ${outputName}"
        VERBATIM
    )
endfunction()
