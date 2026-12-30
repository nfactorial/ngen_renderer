# Spec: material-build. Behaviour changes go through it.
# Builds materials with LAYOUT_HEADER in material_layout's project, and C++ sources that check their structs against the
# headers, and checks one behaviour, named by CHECK:
# - matches: structs agreeing with the layouts compile with every macro, the header gives the layout's values, one by
#   one, as kLayout and in kBuild, and in kSource the paths, from the project's root, of the material and of a model given
#   by path, and two sources including it share its constants.
# - rewrite: the header is written again, with the new layout, when the material changes and its SPIR-V is linked again.
# - mismatches: a struct with its fields swapped, one with an extra field that changes its size, a texture checked at the
#   wrong index, one checked with the wrong kind, count or dimension, and a field or texture the material lacks each fail
#   the build, the compiler output naming the field or texture.
# - unsupported: a block holding something ngen cannot bind (block_failures.cmake) fails the build naming the field, and
#   leaves no SPIR-V.
# - other_drive (Windows): a material, or its model, on another drive than the project's root builds, its header naming
#   neither source, and configure warns that it cannot be reloaded.
# - usage: LAYOUT_HEADER without LAYOUT_NAMESPACE, and the reverse, each stop configure with the function's usage.
# Run with: cmake -DCHECK=<check> -DNGEN_GRAPHICS_CMAKE_DIRECTORY=<graphics/cmake> -DNGEN_INCLUDE_DIRECTORIES=<the
#           include folders of ngen_renderer and what it links, a list> -DWORK_DIR=<dir> -DSLANGC=<slangc> and
#           child_project.cmake's variables (CXX_COMPILER included) -P material_layout.cmake
file(REMOVE_RECURSE "${WORK_DIR}")
set(testShaders "${CMAKE_CURRENT_LIST_DIR}/shaders")
if (CHECK STREQUAL "rewrite")
    # The material is changed in a copy of the shaders, so the repository's own are left alone.
    file(COPY "${testShaders}/" DESTINATION "${WORK_DIR}/shaders")
    set(testShaders "${WORK_DIR}/shaders")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/child_project.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/block_failures.cmake")

set(PROJECT_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/material_layout")
# Escaped, so that the folders stay one argument.
string(REPLACE ";" "\\;" includeDirectories "${NGEN_INCLUDE_DIRECTORIES}")
set(PROJECT_ARGUMENTS -DNGEN_GRAPHICS_CMAKE_DIRECTORY=${NGEN_GRAPHICS_CMAKE_DIRECTORY}
    "-DNGEN_INCLUDE_DIRECTORIES=${includeDirectories}" -DTEST_SHADERS=${testShaders} -DSLANGC_EXECUTABLE=${SLANGC})
# Not every target writes a SPIR-V (the C++ sources are object libraries), so EXPECT_SPIRV is left off.

if (CHECK STREQUAL "usage")
    foreach (variable IN ITEMS HEADER_WITHOUT_NAMESPACE NAMESPACE_WITHOUT_HEADER)
        configureProject(-D${variable}=ON)
        if (configureResult EQUAL 0)
            message(FATAL_ERROR "Configuring with ${variable} succeeded; it must fail:\n${configureOutput}")
        endif()
        # CMake wraps the message's lines, so compare with the whitespace collapsed.
        string(REGEX REPLACE "[ \n]+" " " flat "${configureOutput}")
        if (NOT flat MATCHES "ngen_compile_material\\(<material.slang> MODEL .* \\[LAYOUT_HEADER <file.h> LAYOUT_NAMESPACE <name>\\]\\)")
            message(FATAL_ERROR "The message for ${variable} is not the function's usage:\n${configureOutput}")
        endif()
    endforeach()
    return()
endif()

if (CHECK STREQUAL "other_drive")
    # The other drive is a letter that stands for a copy of the shaders until the end of this check.
    file(COPY "${testShaders}/" DESTINATION "${WORK_DIR}/shaders")
    cmake_path(NATIVE_PATH WORK_DIR NORMALIZE nativeWorkDirectory)
    set(drive "")
    foreach (letter IN ITEMS Y X W V U T S R Q P O N M)
        if (NOT EXISTS "${letter}:/")
            execute_process(COMMAND subst ${letter}: "${nativeWorkDirectory}\\shaders" RESULT_VARIABLE substResult)
            if (substResult EQUAL 0)
                set(drive ${letter}:)
                break()
            endif()
        endif()
    endforeach()
    if (NOT drive)
        message(FATAL_ERROR "No drive letter is free for subst")
    endif()
    # Nothing here stops the script, so the letter is always given back.
    configureProject(-DOTHER_DRIVE=${drive})
    set(targets far_material far_model)
    foreach (target IN LISTS targets)
        build(${target})
        set(${target}Result ${buildResult})
        set(${target}Output "${buildOutput}")
    endforeach()
    execute_process(COMMAND subst ${drive} /d)

    if (NOT configureResult EQUAL 0)
        message(FATAL_ERROR "Configuring with materials on another drive failed:\n${configureOutput}")
    endif()
    # CMake wraps a warning's lines, so compare with the whitespace collapsed.
    string(REGEX REPLACE "[ \n]+" " " flat "${configureOutput}")
    foreach (entry IN ITEMS "materials/unlit_textured.slang|far_material.spv" "models/test_model.slang|far_model.spv")
        string(REPLACE "|" ";" entry "${entry}")
        list(GET entry 0 source)
        list(GET entry 1 output)
        if (NOT flat MATCHES "'${drive}/${source}' is on another drive[^)]*\\), so ${output} cannot be reloaded")
            message(FATAL_ERROR "No warning names ${drive}/${source}:\n${configureOutput}")
        endif()
    endforeach()
    foreach (target IN LISTS targets)
        if (NOT ${target}Result EQUAL 0 OR NOT EXISTS "${WORK_DIR}/build/${target}.spv")
            message(FATAL_ERROR "Building ${target} failed:\n${${target}Output}")
        endif()
        file(READ "${WORK_DIR}/build/layouts/${target}.h" header)
        string(FIND "${header}" "kSource{\"\", \"\"};" position)
        if (position EQUAL -1)
            message(FATAL_ERROR "${target}.h names a source:\n${header}")
        endif()
    endforeach()
    return()
endif()

configureProject()
if (NOT configureResult EQUAL 0)
    message(FATAL_ERROR "Configuring the test project failed:\n${configureOutput}")
endif()

if (CHECK STREQUAL "matches")
    if (configureOutput MATCHES "cannot be reloaded")
        message(FATAL_ERROR "Configure warned of a material on the root's own drive:\n${configureOutput}")
    endif()
    expectBuilt(textured_matches)
    expectBuilt(pair_matches)
    expectBuilt(texture_only_matches)
    expectBuilt(every_kind_matches)
    expectBuilt(no_block_matches)
    expectBuilt(shared_header)
    expectBuilt(game_model)
    # Resources that are not a Texture2D or a SamplerState, and structs of values alone, are described too.
    foreach (name IN ITEMS values buffer array texture_array readable_not_a_struct)
        expectBuilt(${name})
    endforeach()
    function(expectLines file)
        file(READ "${WORK_DIR}/build/layouts/${file}.h" header)
        foreach (expected IN LISTS ARGN)
            string(FIND "${header}" "${expected}" position)
            if (position EQUAL -1)
                message(FATAL_ERROR "${file}.h does not hold '${expected}':\n${header}")
            endif()
        endforeach()
    endfunction()
    # kSource names the sources from the project's root, material_layout, which the shaders are beside, with forward
    # slashes, and the model only when it is given by path.
    set(materials "../shaders/materials")
    set(headers "textured|${materials}/unlit_textured.slang|"
        "no_block|${materials}/standard_plain.slang|"
        "game_model|${materials}/test_model_material.slang|../shaders/models/test_model.slang")
    if (CMAKE_HOST_WIN32)
        expectBuilt(lower_drive)
        list(APPEND headers "lower_drive|${materials}/unlit_textured.slang|")
    endif()
    foreach (entry IN LISTS headers)
        string(REPLACE "|" ";" entry "${entry}")
        list(GET entry 0 header)
        list(GET entry 1 material)
        list(GET entry 2 model)
        foreach (source IN ITEMS "${material}" "${model}")
            if (source AND NOT EXISTS "${PROJECT_DIRECTORY}/${source}")
                message(FATAL_ERROR "No source at ${source} from ${PROJECT_DIRECTORY}")
            endif()
        endforeach()
        expectLines(${header} "kSource{\"${material}\", \"${model}\"}\;")
    endforeach()
    # Every constant of the header is inline, so sources including it share one of each.
    file(READ "${WORK_DIR}/build/layouts/values.h" header)
    string(REPLACE "inline constexpr" "" remaining "${header}")
    if (remaining MATCHES "constexpr")
        message(FATAL_ERROR "values.h declares a constant that is not inline:\n${header}")
    endif()
    # Structs of values are fields of kLayout like any other, and the empty one is not.
    expectLines(values "NamedMaterialField, 2> kLayoutFields{{" "{\"style\", fields::style},"
                "{\"styles\", fields::styles}," "{\"baseTexture\", resources::baseTexture},")
    set(kind "ngen::rhi::BindingKind::")
    set(dimension "ngen::rhi::TextureDimension::")
    set(binding 1)
    foreach (entry IN ITEMS "line|SampledTexture|1|Texture1D" "lines|SampledTexture|1|Texture1DArray"
             "flat|SampledTexture|1|Texture2D" "layers|SampledTexture|1|Texture2DArray"
             "volume|SampledTexture|1|Texture3D" "sky|SampledTexture|1|TextureCube"
             "skies|SampledTexture|1|TextureCubeArray" "smooth|Sampler|1|Texture2D" "items|StorageBuffer|1|Texture2D"
             "bytes|StorageBuffer|1|Texture2D" "texels|TexelBuffer|1|Texture2D" "set|SampledTexture|4|Texture2D"
             "samplers|Sampler|2|Texture2D")
        string(REPLACE "|" ";" entry "${entry}")
        list(GET entry 0 field)
        list(GET entry 1 entryKind)
        list(GET entry 2 count)
        list(GET entry 3 entryDimension)
        expectLines(every_kind
            "LayoutBinding ${field}{${binding}, ${kind}${entryKind}, ${count}, ${dimension}${entryDimension}};")
        math(EXPR binding "${binding} + 1")
    endforeach()
    # A struct of values is one value field, an empty one holds nothing, and neither takes a resource's binding.
    expectLines(values "MaterialField style{0, " "MaterialField styles{"
                "LayoutBinding baseTexture{1, ${kind}SampledTexture, 1, ${dimension}Texture2D};")
    file(READ "${WORK_DIR}/build/layouts/values.h" header)
    if (header MATCHES " nothing")
        message(FATAL_ERROR "values.h describes the empty struct:\n${header}")
    endif()
    # A block that is a texture, with no struct, is one resource named as the block, at binding 0 with no values.
    expectLines(readable_not_a_struct "kParameterSize = 0;"
                "LayoutBinding parameters{0, ${kind}SampledTexture, 1, ${dimension}Texture2D};")
    file(READ "${WORK_DIR}/build/layouts/readable_not_a_struct.h" header)
    string(REGEX MATCHALL "inline constexpr ngen::rhi::LayoutBinding " declarations "${header}")
    list(LENGTH declarations declarationCount)
    if (NOT declarationCount EQUAL 1 OR header MATCHES "MaterialField [a-z]")
        message(FATAL_ERROR "readable_not_a_struct.h does not describe one resource alone:\n${header}")
    endif()
    # The header is written beside the SPIR-V's rule, and says what the reflection gave.
    expectLines(textured
                "namespace textured_layout"
                "kParameterSize = 16\;"
                "MaterialField tint{0, 16}\;"
                "LayoutBinding baseTexture{1, ngen::rhi::BindingKind::SampledTexture, 1, ngen::rhi::TextureDimension::Texture2D}\;"
                "LayoutBinding baseSampler{2, ngen::rhi::BindingKind::Sampler, 1, ngen::rhi::TextureDimension::Texture2D}\;"
                "LayoutBinding maskTexture{3, ngen::rhi::BindingKind::SampledTexture, 1, ngen::rhi::TextureDimension::Texture2D}\;"
                "LayoutBinding maskSampler{4, ngen::rhi::BindingKind::Sampler, 1, ngen::rhi::TextureDimension::Texture2D}\;")
elseif (CHECK STREQUAL "rewrite")
    expectBuilt(textured)
    file(READ "${WORK_DIR}/build/layouts/textured.h" before)
    if (NOT before MATCHES "kParameterSize = 16;" OR before MATCHES "extra")
        message(FATAL_ERROR "The first header is not unlit_textured's layout:\n${before}")
    endif()
    # A second value in the block changes the layout and the SPIR-V; the header follows.
    set(material "${testShaders}/materials/unlit_textured.slang")
    file(READ "${material}" source)
    string(REPLACE "    float4 tint;\n" "    float4 tint;\n    float4 extra;\n" source "${source}")
    file(WRITE "${material}" "${source}")
    expectBuilt(textured)
    file(READ "${WORK_DIR}/build/layouts/textured.h" after)
    foreach (expected IN ITEMS "kParameterSize = 32;" "MaterialField extra{16, 16};" "LayoutBinding maskSampler{4,")
        string(FIND "${after}" "${expected}" position)
        if (position EQUAL -1)
            message(FATAL_ERROR "The header was not written again with '${expected}':\n${after}")
        endif()
    endforeach()
elseif (CHECK STREQUAL "mismatches")
    expectFailure(pair_swapped "NGEN_CHECK_MATERIAL_FIELD: Parameters::albedo differs from pair_layout::fields::albedo")
    expectFailure(textured_extra_field "NGEN_CHECK_MATERIAL_SIZE: sizeof\\(Parameters\\) differs from textured_layout")
    expectFailure(textured_wrong_index "baseTexture in textured_layout is not resource 2")
    expectFailure(textured_unknown_field "glow")
    expectFailure(textured_unknown_texture "glowTexture")
    expectFailure(every_kind_wrong_kind "items in every_kind_layout is not resource 8")
    expectFailure(every_kind_wrong_count "set in every_kind_layout is not resource 11")
    expectFailure(every_kind_wrong_dimension "skies in every_kind_layout is not resource 6")
elseif (CHECK STREQUAL "unsupported")
    expectBlockFailures()
else()
    message(FATAL_ERROR "Unknown CHECK '${CHECK}'")
endif()
