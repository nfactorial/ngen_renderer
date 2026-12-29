# Spec: material-build. Behaviour changes go through it.
#
# Builds materials: a material and its shading model linked with ngen's forward shader into one SPIR-V. Needs
# SLANGC_EXECUTABLE (cmake/shaders.cmake). The functions are global once this file is included, so a project that adds
# ngen with add_subdirectory can call them; they find ngen's shaders through this file's own folder, not the caller's.
include_guard(GLOBAL)

# ngen_compile_slang_module(<source.slang> OUTPUT <file.slang-module> [IMPORT_PATH <dir>...])
# Adds the rule that compiles one Slang source to a .slang-module. slangc writes a depfile naming every file it read
# (the source, its imports, its includes), so the output is rebuilt when any of them changes and not otherwise. The
# output's folder is made first, because slangc reports success without writing when it is missing. Relative paths are
# from the current source folder, and a relative OUTPUT from the current binary folder. The caller depends on <output>.
function(ngen_compile_slang_module source)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "OUTPUT" "IMPORT_PATH")
    if (NOT arg_OUTPUT OR DEFINED arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "ngen_compile_slang_module(<source.slang> OUTPUT <file.slang-module> [IMPORT_PATH <dir>...])")
    endif()

    cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
    cmake_path(ABSOLUTE_PATH arg_OUTPUT BASE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR} NORMALIZE OUTPUT_VARIABLE output)
    cmake_path(GET output PARENT_PATH outputDirectory)
    cmake_path(GET output FILENAME outputName)

    set(importPath)
    foreach (directory IN LISTS arg_IMPORT_PATH)
        cmake_path(ABSOLUTE_PATH directory BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
        list(APPEND importPath -I ${directory})
    endforeach()

    # slangc names the -o path as the depfile's target, so the same absolute path is given to -o, OUTPUT and DEPFILE.
    add_custom_command(
        OUTPUT  ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${source} ${importPath} -o ${output} -depfile ${output}.d
        DEPENDS ${source}
        DEPFILE ${output}.d
        COMMENT "Compiling Slang module ${outputName}"
        VERBATIM
    )
endfunction()

# ngen's own modules, compiled once per build tree into one folder that every material links. Their rules are defined
# here, in the one directory that includes this file; a material in any directory depends on the target that owns them,
# which a file dependency alone would not order across directories.
cmake_path(SET NGEN_MATERIAL_SHADER_DIRECTORY NORMALIZE
           "${CMAKE_CURRENT_LIST_DIR}/../ngen_renderer/shaders/material")
cmake_path(SET NGEN_LIGHTING_SHADER_DIRECTORY NORMALIZE
           "${CMAKE_CURRENT_LIST_DIR}/../ngen_renderer/shaders/lighting")
# Cache variables, because a material may be in a directory that does not inherit this directory's variables.
set(NGEN_MATERIAL_SHADER_DIRECTORY ${NGEN_MATERIAL_SHADER_DIRECTORY} CACHE INTERNAL "ngen's material shaders")
set(NGEN_LIGHTING_SHADER_DIRECTORY ${NGEN_LIGHTING_SHADER_DIRECTORY} CACHE INTERNAL "ngen's lighting shader")
set(NGEN_SHARED_MODULE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ngen_shader_modules CACHE INTERNAL
    "Where ngen's own Slang modules are compiled")
set(ngenSharedModules)
foreach (entry IN ITEMS "${NGEN_LIGHTING_SHADER_DIRECTORY}/lighting" "${NGEN_MATERIAL_SHADER_DIRECTORY}/mesh"
                        "${NGEN_MATERIAL_SHADER_DIRECTORY}/shading" "${NGEN_MATERIAL_SHADER_DIRECTORY}/unlit" "${NGEN_MATERIAL_SHADER_DIRECTORY}/standard")
    cmake_path(GET entry FILENAME name)
    ngen_compile_slang_module(${entry}.slang OUTPUT ${NGEN_SHARED_MODULE_DIRECTORY}/${name}.slang-module
                              IMPORT_PATH ${NGEN_MATERIAL_SHADER_DIRECTORY} ${NGEN_LIGHTING_SHADER_DIRECTORY})
    list(APPEND ngenSharedModules ${NGEN_SHARED_MODULE_DIRECTORY}/${name}.slang-module)
endforeach()
add_custom_target(ngen_shared_slang_modules DEPENDS ${ngenSharedModules})
# The script every material's link runs on its reflection, and the files it includes, which the link depends on too.
# Cache variables, as the directories above are.
cmake_path(SET NGEN_REFLECTION_CHECK NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/material_reflection_check.cmake")
set(NGEN_REFLECTION_CHECK ${NGEN_REFLECTION_CHECK} CACHE INTERNAL "Checks a linked material's reflection")
cmake_path(SET blockCheck NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/material_block_check.cmake")
cmake_path(SET layoutHeaderWriter NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/material_layout_header.cmake")
set(NGEN_REFLECTION_CHECK_INCLUDES ${blockCheck} ${layoutHeaderWriter} CACHE INTERNAL
    "The files the reflection check includes")

# Sets <result> to <path>, an absolute normalised path, relative to the top project's folder, or to nothing when there is
# no such path: on Windows, when it is on another drive.
function(ngen_path_from_root path result)
    set(root "${CMAKE_SOURCE_DIR}")
    foreach (variable IN ITEMS path root)
        # A drive letter names the same drive in either case, which cmake_path does not know.
        if (${variable} MATCHES "^([a-z]):(.*)$")
            set(rest "${CMAKE_MATCH_2}")
            string(TOUPPER ${CMAKE_MATCH_1} drive)
            set(${variable} "${drive}:${rest}")
        endif()
    endforeach()
    cmake_path(RELATIVE_PATH path BASE_DIRECTORY "${root}" OUTPUT_VARIABLE relative)
    set(${result} "${relative}" PARENT_SCOPE)
endfunction()

# ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>
#                       [LAYOUT_HEADER <file.h> LAYOUT_NAMESPACE <name>])
# Adds the rules that build <file.spv>, SPIR-V 1.3 holding vertexMain and fragmentMain. MODEL names a built-in shading
# model, or gives a game's shading model module by path; any other MODEL that is not an existing file stops configure.
# Relative source paths are from the current source folder, and
# a relative OUTPUT from the current binary folder. The caller depends on <file.spv> (a custom target, or as a source
# of a target).
#
# The modules are compiled on their own to .slang-modules, then linked with forward.slang: given to one slangc call as
# sources they form one unit, and their declarations conflict. ngen's lighting, mesh, shading, unlit and standard modules are
# the shared ones above; a game's model and the material are compiled beside the output. A material that exports no
# Material fails at the link. A material and a game model may import helper modules from the material's folder and the
# model's folder; the link compiles them from source. The link also writes the program's reflection, and
# material_reflection_check.cmake fails the build, leaving no SPIR-V, unless the material's resources are its one
# ParameterBlock at set 2, holding only values, resources shaders read and fixed-size arrays of these. A material importing another model links with that model, found
# on the import path, in place of the one MODEL names. With LAYOUT_HEADER the same script then writes that C++ header, in
# namespace <name>, of the material's layout and source paths (ngen/renderer/material_layout.h checks a game's structs
# against it); it is an output of the link's rule, and a relative path is from the current binary folder. The source paths
# are relative to the top project's folder; when one has no such path, both are empty and configure warns that the
# material cannot be reloaded.
function(ngen_compile_material material)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "MODEL;OUTPUT;LAYOUT_HEADER;LAYOUT_NAMESPACE" "")
    if (NOT arg_MODEL OR NOT arg_OUTPUT OR DEFINED arg_UNPARSED_ARGUMENTS
        OR (arg_LAYOUT_HEADER AND NOT arg_LAYOUT_NAMESPACE) OR (arg_LAYOUT_NAMESPACE AND NOT arg_LAYOUT_HEADER))
        message(FATAL_ERROR
            "ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv> "
            "[LAYOUT_HEADER <file.h> LAYOUT_NAMESPACE <name>])")
    endif()

    set(forward ${NGEN_MATERIAL_SHADER_DIRECTORY}/forward.slang)
    set(lightingModule ${NGEN_SHARED_MODULE_DIRECTORY}/lighting.slang-module)
    set(meshModule ${NGEN_SHARED_MODULE_DIRECTORY}/mesh.slang-module)
    set(shadingModule ${NGEN_SHARED_MODULE_DIRECTORY}/shading.slang-module)

    cmake_path(ABSOLUTE_PATH material BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
    cmake_path(ABSOLUTE_PATH arg_OUTPUT BASE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR} NORMALIZE OUTPUT_VARIABLE output)
    cmake_path(GET material STEM materialName)
    cmake_path(GET output PARENT_PATH outputDirectory)
    cmake_path(GET output FILENAME outputName)

    set(moduleDirectory ${output}.modules)
    set(materialModule ${moduleDirectory}/${materialName}.slang-module)
    # The material's folder is on the import path, so it can import helper modules kept in or below it.
    cmake_path(GET material PARENT_PATH materialDirectory)
    set(importPath ${NGEN_MATERIAL_SHADER_DIRECTORY} ${NGEN_LIGHTING_SHADER_DIRECTORY} ${materialDirectory})
    set(model "")  # The path of a game's model; empty for a built-in one.
    if (arg_MODEL STREQUAL "unlit" OR arg_MODEL STREQUAL "standard")
        set(modelModule ${NGEN_SHARED_MODULE_DIRECTORY}/${arg_MODEL}.slang-module)
    else()
        # A game's model is imported by name, so its folder is on the import path beside ngen's.
        cmake_path(ABSOLUTE_PATH arg_MODEL BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE model)
        # Stops a misspelt built-in name (Unlit) being reported as a missing file at build time.
        if (NOT EXISTS "${model}")
            message(FATAL_ERROR
                "ngen_compile_material: MODEL '${arg_MODEL}' is neither a built-in model name (unlit, standard) nor "
                "an existing file (resolved to '${model}')")
        endif()
        cmake_path(GET model PARENT_PATH modelDirectory)
        cmake_path(GET model STEM modelName)
        list(APPEND importPath ${modelDirectory})
        set(modelModule ${moduleDirectory}/${modelName}.slang-module)
        ngen_compile_slang_module(${model} OUTPUT ${modelModule} IMPORT_PATH ${importPath})
    endif()
    ngen_compile_slang_module(${material} OUTPUT ${materialModule} IMPORT_PATH ${importPath})

    set(layoutOutputs)
    set(layoutMakeDirectory)
    set(layoutArguments)
    if (arg_LAYOUT_HEADER)
        cmake_path(ABSOLUTE_PATH arg_LAYOUT_HEADER BASE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR} NORMALIZE
                   OUTPUT_VARIABLE layoutHeader)
        cmake_path(GET layoutHeader PARENT_PATH layoutDirectory)
        set(layoutOutputs ${layoutHeader})
        set(layoutMakeDirectory COMMAND ${CMAKE_COMMAND} -E make_directory ${layoutDirectory})
        # The header names the sources from the project's root, so it holds no path of the machine it was built on.
        ngen_path_from_root("${material}" materialSource)
        set(modelSource "")
        set(unreachable "")
        if (model)
            ngen_path_from_root("${model}" modelSource)
            if (NOT modelSource)
                set(unreachable "${model}")
            endif()
        endif()
        if (NOT materialSource)
            set(unreachable "${material}")
        endif()
        if (unreachable)
            message(WARNING
                "ngen_compile_material: '${unreachable}' is on another drive than the project's root folder "
                "('${CMAKE_SOURCE_DIR}'), so ${outputName} cannot be reloaded")
            set(materialSource "")
            set(modelSource "")
        endif()
        set(layoutArguments -DLAYOUT_HEADER=${layoutHeader} -DLAYOUT_NAMESPACE=${arg_LAYOUT_NAMESPACE}
            -DMATERIAL_SOURCE=${materialSource} -DMODEL_SOURCE=${modelSource})
    endif()

    set(linkPath)
    foreach (directory IN LISTS importPath)
        list(APPEND linkPath -I ${directory})
    endforeach()
    # The import path comes before the modules because slangc resolves a module's imports as it loads that module; this
    # is what compiles helpers from source at the link.
    # The target is named so the link is ordered after the shared modules, whichever directory this is called from.
    add_custom_command(
        OUTPUT  ${output} ${layoutOutputs}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDirectory}
        ${layoutMakeDirectory}
        COMMAND ${SLANGC_EXECUTABLE} ${linkPath} ${forward} ${lightingModule} ${meshModule} ${shadingModule}
                ${modelModule} ${materialModule} -target spirv -profile spirv_1_3 -fvk-use-entrypoint-name
                -entry vertexMain -stage vertex -entry fragmentMain -stage fragment -o ${output}
                -depfile ${output}.d -reflection-json ${output}.json
        COMMAND ${CMAKE_COMMAND} -DREFLECTION=${output}.json -DSPIRV=${output} -DOUTPUT_NAME=${outputName}
                ${layoutArguments}
                -P ${NGEN_REFLECTION_CHECK}
        DEPENDS ${forward} ${lightingModule} ${meshModule} ${shadingModule} ${modelModule} ${materialModule}
                ngen_shared_slang_modules ${NGEN_REFLECTION_CHECK} ${NGEN_REFLECTION_CHECK_INCLUDES}
        DEPFILE ${output}.d
        COMMENT "Linking material ${outputName}"
        VERBATIM
    )
endfunction()
