# example_frame_step: what the frame loop does after each render, a pure function with no SDL so a test can link it alone.
add_library(example_frame_step STATIC support/frame_step.cpp)
target_include_directories(example_frame_step PUBLIC support)
target_link_libraries(example_frame_step PUBLIC ngen::platform ngen::renderer)

# example_support: SDL start-up, the window, device and renderer, the frame loop, failure reporting, shader loading,
# shutdown, the saved pipeline cache, and the geometry, material parameter, texture, matrix and projection helpers,
# shared by the examples.
# Each example executable supplies only its scene.
add_library(example_support STATIC support/run.cpp support/draw_frame.cpp support/failure.cpp support/shader.cpp support/geometry.cpp
    support/texture.cpp support/matrix.cpp support/message_sink.cpp support/pipeline_cache_file.cpp support/projection.cpp)
target_link_libraries(example_support PUBLIC example_frame_step ngen::platform_sdl ngen::renderer ngen::rhi_vulkan)

# Compiles a Slang shader to SPIR-V next to <target>'s executable (or into the APK's assets on Android), where the
# example loads it from (shaders/<name>.spv, relative to the working directory). Arguments after <name> are
# ngen_compile_slang's: [FRAGMENT_ENTRIES <name>...].
function(example_add_shader target name)
    set(output ${CMAKE_CURRENT_BINARY_DIR}/${target}_shaders/${name}.spv)
    ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/${name}.slang ${output} ${ARGN})
    example_install_shader(${target} ${name} ${output})
endfunction()

# Compiles a material (ngen_compile_material, for the Standard model) to shaders/<name>.spv next to <target>'s executable,
# and writes its layout header, <name>_material_layout.h in namespace <name>_material_layout, which <target> includes to
# check its parameters against the material.
function(example_add_material target name material)
    set(output ${CMAKE_CURRENT_BINARY_DIR}/${target}_shaders/${name}.spv)
    set(layoutDirectory ${CMAKE_CURRENT_BINARY_DIR}/${target}_layout)
    set(layoutHeader ${layoutDirectory}/${name}_material_layout.h)
    ngen_compile_material(${material} MODEL standard OUTPUT ${output}
                          LAYOUT_HEADER ${layoutHeader} LAYOUT_NAMESPACE ${name}_material_layout)
    target_sources(${target} PRIVATE ${layoutHeader})
    target_include_directories(${target} PRIVATE ${layoutDirectory})
    example_install_shader(${target} ${name} ${output})
endfunction()

# Copies the compiled <output> to shaders/<name>.spv beside <target>'s executable (or into the APK's assets on Android)
# and makes <target> depend on the copy. The copy is a build output of its own, so it is remade exactly when <output>
# changes, and not at all when nothing did.
function(example_install_shader target name output)
    if (ANDROID)
        # The Gradle project packages the shaders as the APK's assets, from the folder it passes here.
        if (NOT NGEN_ANDROID_ASSETS_DIR)
            message(FATAL_ERROR "An Android build needs NGEN_ANDROID_ASSETS_DIR, the folder packaged as the APK's assets.")
        endif()
        set(destination ${NGEN_ANDROID_ASSETS_DIR}/shaders)
    else()
        # OUTPUT cannot use $<TARGET_FILE_DIR>, so this repeats where the executable lands: <binary dir>/<config> for a
        # multi-config generator, <binary dir> otherwise.
        get_property(multiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
        if (multiConfig)
            set(destination ${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/shaders)
        else()
            set(destination ${CMAKE_CURRENT_BINARY_DIR}/shaders)
        endif()
    endif()

    set(copy ${destination}/${name}.spv)
    add_custom_command(
        OUTPUT ${copy}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${destination}
        COMMAND ${CMAKE_COMMAND} -E copy ${output} ${copy}
        DEPENDS ${output}
        VERBATIM
    )
    add_custom_target(${target}_${name}_shader DEPENDS ${copy})
    add_dependencies(${target} ${target}_${name}_shader)
endfunction()

# A shared SDL3 needs its DLL next to the executable on Windows.
function(example_copy_runtime_dlls target)
    if (WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            # Skipped when there are no DLLs (e.g. SDL3 built statically).
            COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:${target}>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:${target}>;$<TARGET_FILE_DIR:${target}>>"
            COMMAND_EXPAND_LISTS
        )
    endif()
endfunction()

# Settings every example executable shares.
function(example_configure target)
    target_link_libraries(${target} PRIVATE example_support)

    # On macOS and Linux each main() is the program's own rather than going through SDL's main redirection. Android
    # enters through SDL_main, and so does Windows, where the executable is a GUI program that opens no console.
    if (WIN32)
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
    elseif (NOT ANDROID)
        target_compile_definitions(${target} PRIVATE SDL_MAIN_HANDLED)
    endif()

    example_copy_runtime_dlls(${target})

    # Run from the executable's folder in Visual Studio so the relative shader paths resolve.
    set_target_properties(${target} PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY $<TARGET_FILE_DIR:${target}>)
endfunction()

if (ANDROID)
    # SDL's Java activity loads the triangle example as libmain.so and enters it through SDL_main.
    add_library(example_triangle SHARED triangle/main.cpp triangle/triangle.cpp)
    set_target_properties(example_triangle PROPERTIES OUTPUT_NAME main)
else()
    add_executable(example_triangle triangle/main.cpp triangle/triangle.cpp)
endif()
example_configure(example_triangle)
example_add_shader(example_triangle triangle)

# The sprites, mesh, materials, instances and post effects examples are not built for Android: the APK packages the
# triangle only.
if (NOT ANDROID)
    add_executable(example_sprites sprites/main.cpp sprites/sprites.cpp)
    example_configure(example_sprites)

    # The mesh example draws the sprites over its die, so it compiles the sprites' scene too.
    add_executable(example_mesh mesh/main.cpp mesh/mesh.cpp sprites/sprites.cpp)
    example_configure(example_mesh)
    example_add_material(example_mesh mesh mesh/mesh_material.slang)

    add_executable(example_materials materials/main.cpp materials/materials.cpp)
    example_configure(example_materials)
    example_add_material(example_materials tile materials/tile_material.slang)

    add_executable(example_instances instances/main.cpp instances/instances.cpp)
    example_configure(example_instances)
    example_add_material(example_instances cube instances/cube_material.slang)

    # The post effects example draws the sprites over its result, so it compiles the sprites' scene too.
    add_executable(example_post_effects post_effects/main.cpp post_effects/post_effects.cpp sprites/sprites.cpp)
    example_configure(example_post_effects)
    example_add_material(example_post_effects glow post_effects/glow_material.slang)
    example_add_shader(example_post_effects post_effects FRAGMENT_ENTRIES brightMain blurMain toneMapMain)
endif()

# With a compiled shader (the triangle's or the post effects') or material (the mesh's, the materials', the instances' or
# the post effects') missing, the example reports it and exits with status 1, printing nothing to stdout.
# Each example, run and closed, exits with status 0 and prints nothing: that needs a GPU and a window, so it is checked by
# running them (the human check), not here.
if (NGEN_BUILD_TESTS)
    add_executable(example_support_tests tests/frame_step_tests.cpp tests/projection_tests.cpp
        tests/parameters_tests.cpp support/projection.cpp)
    target_link_libraries(example_support_tests PRIVATE example_frame_step ngen::renderer GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(example_support_tests)

    if (WIN32)
        add_test(NAME example_triangle_gui_subsystem
            COMMAND ${CMAKE_COMMAND}
                -DEXECUTABLE=$<TARGET_FILE:example_triangle>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/windows_subsystem.cmake
        )
    endif()

    add_test(NAME example_missing_shader
        COMMAND ${CMAKE_COMMAND}
            -DEXAMPLE=$<TARGET_FILE:example_triangle>
            -DMISSING_FILE=shaders/triangle.spv
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_shader_cwd
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
    )
    if (NOT ANDROID)
        # One frame of the frame loop, with a scene of the test's own on the fake device.
        add_executable(example_draw_frame_tests tests/draw_frame_tests.cpp)
        target_link_libraries(example_draw_frame_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        example_copy_runtime_dlls(example_draw_frame_tests)
        gtest_discover_tests(example_draw_frame_tests)

        # The triangle's scene on the fake device.
        add_executable(example_triangle_tests tests/triangle_tests.cpp triangle/triangle.cpp)
        # The shader is example_triangle's build output.
        add_dependencies(example_triangle_tests example_triangle)
        target_include_directories(example_triangle_tests PRIVATE triangle)
        target_link_libraries(example_triangle_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        target_compile_definitions(example_triangle_tests PRIVATE
            NGEN_TEST_TRIANGLE_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_triangle_shaders/triangle.spv"
        )
        example_copy_runtime_dlls(example_triangle_tests)
        gtest_discover_tests(example_triangle_tests)

        add_test(NAME example_mesh_missing_material
            COMMAND ${CMAKE_COMMAND}
                -DEXAMPLE=$<TARGET_FILE:example_mesh>
                -DMISSING_FILE=shaders/mesh.spv
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_material_cwd
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
        )
        add_test(NAME example_materials_missing_material
            COMMAND ${CMAKE_COMMAND}
                -DEXAMPLE=$<TARGET_FILE:example_materials>
                -DMISSING_FILE=shaders/tile.spv
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_tile_material_cwd
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
        )

        # The materials example's scene on the fake device, what run is given (the message sink and the cache file),
        # and, on a real device and labelled gpu, what its material outputs.
        add_executable(example_materials_tests tests/materials_tests.cpp tests/tile_material_tests.cpp
            materials/materials.cpp)
        # The material and its layout header are example_materials' build outputs.
        add_dependencies(example_materials_tests example_materials)
        target_include_directories(example_materials_tests PRIVATE
            materials
            ${CMAKE_CURRENT_BINARY_DIR}/example_materials_layout
        )
        target_link_libraries(example_materials_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        target_compile_definitions(example_materials_tests PRIVATE
            NGEN_TEST_TILE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_materials_shaders/tile.spv"
        )
        example_copy_runtime_dlls(example_materials_tests)
        gtest_discover_tests(example_materials_tests TEST_FILTER "TileMaterial*" PROPERTIES LABELS gpu)
        gtest_discover_tests(example_materials_tests TEST_FILTER "-TileMaterial*")

        # The mesh example's scene on the fake device and, on a real device and labelled gpu, what its material
        # outputs.
        add_executable(example_mesh_tests tests/mesh_tests.cpp tests/mesh_material_tests.cpp
            mesh/mesh.cpp sprites/sprites.cpp)
        # The material and its layout header are example_mesh's build outputs.
        add_dependencies(example_mesh_tests example_mesh)
        target_include_directories(example_mesh_tests PRIVATE
            mesh
            ${CMAKE_CURRENT_BINARY_DIR}/example_mesh_layout
        )
        target_link_libraries(example_mesh_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        target_compile_definitions(example_mesh_tests PRIVATE
            NGEN_TEST_MESH_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_mesh_shaders/mesh.spv"
        )
        example_copy_runtime_dlls(example_mesh_tests)
        gtest_discover_tests(example_mesh_tests TEST_FILTER "MeshMaterial*" PROPERTIES LABELS gpu)
        gtest_discover_tests(example_mesh_tests TEST_FILTER "-MeshMaterial*")

        add_test(NAME example_instances_missing_material
            COMMAND ${CMAKE_COMMAND}
                -DEXAMPLE=$<TARGET_FILE:example_instances>
                -DMISSING_FILE=shaders/cube.spv
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_cube_material_cwd
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
        )

        # The instances example's scene on the fake device and, on a real device and labelled gpu, what its material
        # outputs.
        add_executable(example_instances_tests tests/instances_tests.cpp tests/cube_material_tests.cpp
            instances/instances.cpp)
        # The material and its layout header are example_instances' build outputs.
        add_dependencies(example_instances_tests example_instances)
        target_include_directories(example_instances_tests PRIVATE
            instances
            ${CMAKE_CURRENT_BINARY_DIR}/example_instances_layout
        )
        target_link_libraries(example_instances_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        target_compile_definitions(example_instances_tests PRIVATE
            NGEN_TEST_CUBE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_instances_shaders/cube.spv"
        )
        example_copy_runtime_dlls(example_instances_tests)
        gtest_discover_tests(example_instances_tests TEST_FILTER "CubeMaterial*" PROPERTIES LABELS gpu)
        gtest_discover_tests(example_instances_tests TEST_FILTER "-CubeMaterial*")

        # Each of the post effects example's two files missing while the other is beside it.
        foreach (entry IN ITEMS "material;glow;post_effects" "shader;post_effects;glow")
            list(GET entry 0 kind)
            list(GET entry 1 missing)
            list(GET entry 2 present)
            add_test(NAME example_post_effects_missing_${kind}
                COMMAND ${CMAKE_COMMAND}
                    -DEXAMPLE=$<TARGET_FILE:example_post_effects>
                    -DMISSING_FILE=shaders/${missing}.spv
                    -DPRESENT_FILE=$<TARGET_FILE_DIR:example_post_effects>/shaders/${present}.spv
                    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_post_effects_${kind}_cwd
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
            )
        endforeach()

        # The post effects example's scene on the fake device and, on a real device and labelled gpu, what its effects'
        # shaders and its material output.
        add_executable(example_post_effects_tests tests/post_effects_tests.cpp tests/post_effects_shader_tests.cpp
            post_effects/post_effects.cpp sprites/sprites.cpp)
        # The material, its layout header and the shader are example_post_effects' build outputs.
        add_dependencies(example_post_effects_tests example_post_effects)
        target_include_directories(example_post_effects_tests PRIVATE
            post_effects
            ${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_layout
        )
        target_link_libraries(example_post_effects_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        target_compile_definitions(example_post_effects_tests PRIVATE
            NGEN_TEST_GLOW_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_shaders/glow.spv"
            NGEN_TEST_POST_EFFECTS_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_shaders/post_effects.spv"
        )
        example_copy_runtime_dlls(example_post_effects_tests)
        gtest_discover_tests(example_post_effects_tests TEST_FILTER "PostEffectsShader*" PROPERTIES LABELS gpu)
        gtest_discover_tests(example_post_effects_tests TEST_FILTER "-PostEffectsShader*")
    endif()
endif()
