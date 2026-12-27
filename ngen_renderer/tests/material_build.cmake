# Spec: material-build. Behaviour changes go through it.
# Builds materials in material_build's project, from copies of ngen's sources, and checks one behaviour of
# ngen_compile_material, named by CHECK:
# - rebuild: each output is rebuilt when forward.slang, lighting.slang, mesh.slang, shading.slang, its model's source, its
#   material's source or any of the reflection check's three scripts changes, and not when nothing has; ngen's own modules
#   are compiled once for both materials.
# - helpers: a material importing a helper in a subfolder, which imports a second helper, is rebuilt when the second
#   helper changes, and not when nothing has; a game's model importing a helper of its own is rebuilt when that helper
#   changes.
# - module: ngen_compile_slang_module rebuilds a module when its source, a module it imports indirectly or a file
#   it includes changes, and not when nothing has.
# - model_path: a MODEL that is neither built-in nor an existing file (Unlit) stops configure, naming the value given and
#   the built-in names.
# - no_export: a material that exports no Material fails the build, at the link.
# - resource_set: a material resource or value outside its one ParameterBlock at set 2 fails the build with a message
#   naming the parameter and where it is, and leaves no SPIR-V; materials with a block of values and textures, and of
#   one texture alone, pass.
# - constant: a material declaring a specialization constant of its own fails the build with a message naming it, and leaves
#   no SPIR-V, whether or not it takes the id or the name of one of ngen's.
# - block: a material whose block holds only what ngen can bind builds, and one holding something it cannot
#   (block_failures.cmake) fails the build naming the field, and leaves no SPIR-V, with no layout header asked for.
# - model_members: a game's shading model that omits Surface, kId or kDeferrable fails the build, at the link.
# Run with: cmake -DCHECK=<check> -DSOURCE_ROOT=<ngen> -DWORK_DIR=<dir> -DSLANGC=<slangc> and child_project.cmake's
#           variables (its project enables no language, so CXX_COMPILER is not given) -P material_build.cmake
file(REMOVE_RECURSE "${WORK_DIR}")
set(copy "${WORK_DIR}/ngen")
set(shaders "${WORK_DIR}/shaders")
file(COPY "${SOURCE_ROOT}/cmake/shaders.cmake" "${SOURCE_ROOT}/cmake/materials.cmake"
     "${SOURCE_ROOT}/cmake/material_reflection_check.cmake" "${SOURCE_ROOT}/cmake/material_block_check.cmake"
     "${SOURCE_ROOT}/cmake/material_layout_header.cmake" DESTINATION "${copy}/cmake")
file(COPY "${SOURCE_ROOT}/ngen_renderer/shaders" DESTINATION "${copy}/ngen_renderer")
file(COPY "${SOURCE_ROOT}/ngen_renderer/tests/shaders/" DESTINATION "${shaders}")

include("${CMAKE_CURRENT_LIST_DIR}/child_project.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/block_failures.cmake")
set(PROJECT_DIRECTORY "${SOURCE_ROOT}/ngen_renderer/tests/material_build")
set(PROJECT_ARGUMENTS -DNGEN_COPY=${copy} -DTEST_SHADERS=${shaders} -DSLANGC_EXECUTABLE=${SLANGC})
# Each target built through expectBuilt and expectFailure writes <target>.spv.
set(EXPECT_SPIRV ON)

if (CHECK STREQUAL "model_path")
    configureProject(-DBAD_MODEL=Unlit)
    if (configureResult EQUAL 0)
        message(FATAL_ERROR "Configuring with MODEL Unlit succeeded; it must fail:\n${configureOutput}")
    endif()
    # CMake wraps the message's lines, so compare with the whitespace collapsed.
    string(REGEX REPLACE "[ \n]+" " " flat "${configureOutput}")
    foreach (name IN ITEMS "'Unlit'" "unlit" "standard")
        if (NOT flat MATCHES "${name}")
            message(FATAL_ERROR "The message for MODEL Unlit does not name ${name}:\n${configureOutput}")
        endif()
    endforeach()
    return()
endif()

configureProject()
if (NOT configureResult EQUAL 0)
    message(FATAL_ERROR "Configuring the test project failed:\n${configureOutput}")
endif()

# Touches `file`, rebuilds `target` and checks its output was linked again.
function(expectRelinkedAfterTouching file target)
    file(TOUCH_NOCREATE "${file}")
    expectBuilt(${target})
    if (NOT buildOutput MATCHES "Linking material ${target}\\.spv")
        message(FATAL_ERROR "Touching ${file} did not rebuild ${target}.spv:\n${buildOutput}")
    endif()
endfunction()

if (CHECK STREQUAL "rebuild")
    # Two materials share ngen's modules: the second one's build compiles none of them, and no material has copies.
    expectBuilt(unlit_textured)
    expectBuilt(test_model_material)
    if (buildOutput MATCHES "Compiling Slang module (lighting|mesh|shading|unlit|standard)")
        message(FATAL_ERROR "Building a second material compiled ngen's shared modules again:\n${buildOutput}")
    endif()
    file(GLOB_RECURSE lightingModules "${WORK_DIR}/build/*lighting.slang-module")
    list(LENGTH lightingModules lightingModuleCount)
    if (NOT lightingModuleCount EQUAL 1)
        message(FATAL_ERROR "Expected one shared lighting.slang-module, found: ${lightingModules}")
    endif()

    foreach (target IN ITEMS unlit_textured test_model_material)
        expectBuilt(${target})
        if (buildOutput MATCHES "Linking material")
            message(FATAL_ERROR "Building ${target} again with nothing changed linked it again:\n${buildOutput}")
        endif()
    endforeach()

    set(materialShaders "${copy}/ngen_renderer/shaders/material")
    # A shared module no linked model uses is rebuilt when touched, but no material is linked again.
    file(TOUCH_NOCREATE "${materialShaders}/standard.slang")
    expectBuilt(unlit_textured)
    if (NOT buildOutput MATCHES "Compiling Slang module standard\\.slang-module")
        message(FATAL_ERROR "Touching standard.slang did not rebuild its module:\n${buildOutput}")
    endif()
    if (buildOutput MATCHES "Linking material")
        message(FATAL_ERROR "Touching the unused standard.slang linked unlit_textured again:\n${buildOutput}")
    endif()
    expectRelinkedAfterTouching("${materialShaders}/forward.slang" unlit_textured)
    expectRelinkedAfterTouching("${copy}/ngen_renderer/shaders/lighting/lighting.slang" unlit_textured)
    expectRelinkedAfterTouching("${materialShaders}/mesh.slang" unlit_textured)
    expectRelinkedAfterTouching("${materialShaders}/shading.slang" unlit_textured)
    expectRelinkedAfterTouching("${materialShaders}/unlit.slang" unlit_textured)
    expectRelinkedAfterTouching("${shaders}/materials/unlit_textured.slang" unlit_textured)
    expectRelinkedAfterTouching("${shaders}/models/test_model.slang" test_model_material)
    expectRelinkedAfterTouching("${shaders}/materials/test_model_material.slang" test_model_material)
    foreach (script IN ITEMS material_reflection_check material_block_check material_layout_header)
        expectRelinkedAfterTouching("${copy}/cmake/${script}.cmake" unlit_textured)
    endforeach()
elseif (CHECK STREQUAL "helpers")
    expectBuilt(unlit_helpers)
    expectBuilt(unlit_helpers)
    if (buildOutput MATCHES "Linking material")
        message(FATAL_ERROR "Building unlit_helpers again with nothing changed linked it again:\n${buildOutput}")
    endif()
    expectRelinkedAfterTouching("${shaders}/materials/helpers/curve.slang" unlit_helpers)
    expectRelinkedAfterTouching("${shaders}/materials/helpers/noise.slang" unlit_helpers)
    # A game's model may import a helper of its own.
    expectBuilt(helped_model_material)
    expectRelinkedAfterTouching("${shaders}/models/model_helpers/darken.slang" helped_model_material)
elseif (CHECK STREQUAL "module")
    set(module "${WORK_DIR}/build/chain_top.slang-module")
    build(chain_top)
    if (NOT buildResult EQUAL 0 OR NOT EXISTS "${module}")
        message(FATAL_ERROR "Building chain_top made no module:\n${buildOutput}")
    endif()
    build(chain_top)
    if (buildOutput MATCHES "Compiling Slang module chain_top")
        message(FATAL_ERROR "Building chain_top again with nothing changed compiled it again:\n${buildOutput}")
    endif()
    # The module's own rule, apart from any link, runs after each of: its source, a module it imports only through
    # chain_mid, and a file it includes.
    foreach (file IN ITEMS chain_top.slang chain_leaf.slang chain_included.slangh)
        file(TOUCH_NOCREATE "${shaders}/modules/${file}")
        build(chain_top)
        if (NOT buildResult EQUAL 0 OR NOT buildOutput MATCHES "Compiling Slang module chain_top")
            message(FATAL_ERROR "Touching ${file} did not rebuild chain_top.slang-module:\n${buildOutput}")
        endif()
    endforeach()
elseif (CHECK STREQUAL "no_export")
    expectFailure(no_export "E45001")
elseif (CHECK STREQUAL "resource_set")
    expectBuilt(unlit_textured)
    expectBuilt(unlit_texture_only)
    expectFailure(bad_texture_set0 "'stray' is at set 0 binding 1")
    expectFailure(bad_loose_texture "'stray' is at set 0 binding [0-9]+")
    expectFailure(bad_second_block
                  "'second' is a ParameterBlock at set 3; a material's resources belong in its ParameterBlock at set 2")
    expectFailure(bad_loose_value
                  "'stray' is a loose value; a material's resources belong in its ParameterBlock at set 2")
    # A variable using several binding categories (a value and a texture) is reported by its descriptor slot.
    expectFailure(bad_loose_struct "'stray' is at set 0 binding [0-9]+")
    expectFailure(bad_push_constant "'extraConstants' is a push constant")
    # The output is named, and a failed check leaves nothing, so the next build runs the rule and fails again.
    expectFailure(bad_texture_set0 "ngen_compile_material: bad_texture_set0\\.spv: ")
elseif (CHECK STREQUAL "constant")
    set(isConstant "is bound as specializationConstant")
    expectFailure(bad_constant "ngen_compile_material: bad_constant\\.spv: 'extra' ${isConstant}")
    # ngen's constants are known by name and id together, so neither alone passes.
    expectFailure(bad_constant_id "'extra' ${isConstant}")
    expectFailure(bad_constant_name "'alphaFades' ${isConstant}")
elseif (CHECK STREQUAL "block")
    foreach (name IN ITEMS every_kind values buffer array texture_array not_a_struct)
        expectBuilt(layout_${name})
    endforeach()
    expectBlockFailures()
elseif (CHECK STREQUAL "model_members")
    # slangc names the missing member in its error.
    expectFailure(bad_no_surface "required interface member 'Surface'")
    expectFailure(bad_no_id "required interface member 'kId'")
    expectFailure(bad_no_deferrable "required interface member 'kDeferrable'")
else()
    message(FATAL_ERROR "Unknown CHECK '${CHECK}'")
endif()
