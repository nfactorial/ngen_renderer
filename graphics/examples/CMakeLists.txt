# Spec: example. Behaviour changes go through it.

# example_frame_step: what the frame loop does after each render, a pure function with no SDL so a test can link it alone.
add_library(example_frame_step STATIC support/frame_step.cpp)
target_include_directories(example_frame_step PUBLIC support)
target_link_libraries(example_frame_step PUBLIC ngen::platform ngen::renderer)

# example_support: SDL start-up, the window, device and renderer, the frame loop, failure reporting, shader loading,
# shutdown, the saved pipeline cache, material reloading, and the geometry, die, material parameter, texture, matrix and
# projection helpers, shared by the examples.
# Each example executable supplies only its scene.
add_library(example_support STATIC support/run.cpp support/draw_frame.cpp support/failure.cpp support/shader.cpp support/geometry.cpp
    support/die.cpp support/texture.cpp support/matrix.cpp support/message_sink.cpp support/pipeline_cache_file.cpp support/projection.cpp)
target_link_libraries(example_support PUBLIC example_frame_step ngen::platform_sdl ngen::renderer ngen::rhi_vulkan)
# Reloading materials whose source is saved, in every configuration but the release ones, where the library is built.
ngen_use_material_reload(example_support)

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
    ngen_use_material_reload(${target})

    # Run from the executable's folder in Visual Studio so the relative shader paths resolve.
    set_target_properties(${target} PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY $<TARGET_FILE_DIR:${target}>)
endfunction()

# A scene's test program: a GoogleTest program of SOURCES, built after EXAMPLE, whose compiled files it reads, with the
# example's own folder (named as the example is, without example_) and its material layout headers on its include path.
# The tests matching GPU_TESTS are labelled gpu and the others are not.
function(example_add_scene_tests target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "EXAMPLE;GPU_TESTS" "SOURCES;DEFINITIONS")
    if (DEFINED arg_UNPARSED_ARGUMENTS OR DEFINED arg_KEYWORDS_MISSING_VALUES
        OR NOT DEFINED arg_EXAMPLE OR NOT DEFINED arg_SOURCES OR NOT DEFINED arg_DEFINITIONS)
        message(FATAL_ERROR "example_add_scene_tests(<target> EXAMPLE <example> SOURCES <file>... "
                            "DEFINITIONS <definition>... [GPU_TESTS <pattern>])")
    endif()

    add_executable(${target} ${arg_SOURCES})
    add_dependencies(${target} ${arg_EXAMPLE})
    string(REGEX REPLACE "^example_" "" folder ${arg_EXAMPLE})
    target_include_directories(${target} PRIVATE ${folder})
    # An example's own include directories are its materials' layout headers' (example_add_material), if it has any.
    get_target_property(layoutDirectories ${arg_EXAMPLE} INCLUDE_DIRECTORIES)
    if (layoutDirectories)
        target_include_directories(${target} PRIVATE ${layoutDirectories})
    endif()
    target_link_libraries(${target} PRIVATE example_support ngen_renderer_test_support GTest::gtest_main)
    # The project's root, which the source paths of the materials' layout headers are relative to.
    target_compile_definitions(${target} PRIVATE NGEN_TEST_PROJECT_ROOT="${CMAKE_SOURCE_DIR}" ${arg_DEFINITIONS})
    example_copy_runtime_dlls(${target})

    if (DEFINED arg_GPU_TESTS)
        gtest_discover_tests(${target} TEST_FILTER "${arg_GPU_TESTS}" PROPERTIES LABELS gpu)
        gtest_discover_tests(${target} TEST_FILTER "-${arg_GPU_TESTS}")
    else()
        gtest_discover_tests(${target})
    endif()
endfunction()

# A test that runs EXAMPLE in a folder of the test's own without shaders/<MISSING>.spv, holding shaders/<PRESENT>.spv
# when given, and passes when the example reports the missing file, prints nothing to stdout and exits with status 1.
function(example_add_missing_file_test name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "EXAMPLE;MISSING;PRESENT" "")
    if (DEFINED arg_UNPARSED_ARGUMENTS OR DEFINED arg_KEYWORDS_MISSING_VALUES
        OR NOT DEFINED arg_EXAMPLE OR NOT DEFINED arg_MISSING)
        message(FATAL_ERROR "example_add_missing_file_test(<name> EXAMPLE <example> MISSING <file> [PRESENT <file>])")
    endif()

    set(present)
    if (DEFINED arg_PRESENT)
        set(present -DPRESENT_FILE=$<TARGET_FILE_DIR:${arg_EXAMPLE}>/shaders/${arg_PRESENT}.spv)
    endif()
    add_test(NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DEXAMPLE=$<TARGET_FILE:${arg_EXAMPLE}>
            -DMISSING_FILE=shaders/${arg_MISSING}.spv
            ${present}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/${name}_cwd
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
    )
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

# The sprites, mesh, materials, instances, post effects, photometric and upscaled examples are not built for Android:
# the APK packages the triangle only.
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

    add_executable(example_photometric photometric/main.cpp photometric/photometric.cpp)
    example_configure(example_photometric)
    example_add_material(example_photometric ivory photometric/ivory_material.slang)

    # The upscaled example draws the sprites over its upscaled die, so it compiles the sprites' scene too.
    add_executable(example_upscaled upscaled/main.cpp upscaled/upscaled.cpp sprites/sprites.cpp)
    example_configure(example_upscaled)
    example_add_material(example_upscaled die upscaled/die_material.slang)
endif()

# With a compiled shader (the triangle's or the post effects') or material (the mesh's, the materials', the instances',
# the post effects', the photometric's or the upscaled's) missing, or with a wrong argument to the upscaled example, the
# example reports it and exits with status 1, printing nothing to stdout. Each example, run and closed, exits with
# status 0 and prints nothing: that needs a GPU and a window, so it is checked by running them (the human check), not
# here.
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

    example_add_missing_file_test(example_missing_shader EXAMPLE example_triangle MISSING triangle)
    if (NOT ANDROID)
        # One frame of the frame loop, with a scene of the test's own, the shared cube's buffers, the shared die's
        # buffers and texture, on the fake device.
        add_executable(example_draw_frame_tests tests/draw_frame_tests.cpp tests/geometry_tests.cpp tests/die_tests.cpp)
        target_link_libraries(example_draw_frame_tests PRIVATE
            example_support ngen_renderer_test_support GTest::gtest_main)
        example_copy_runtime_dlls(example_draw_frame_tests)
        gtest_discover_tests(example_draw_frame_tests)

        # The triangle's scene on the fake device.
        example_add_scene_tests(example_triangle_tests
            EXAMPLE example_triangle
            SOURCES tests/triangle_tests.cpp triangle/triangle.cpp
            DEFINITIONS NGEN_TEST_TRIANGLE_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_triangle_shaders/triangle.spv"
        )

        example_add_missing_file_test(example_mesh_missing_material EXAMPLE example_mesh MISSING mesh)
        example_add_missing_file_test(example_materials_missing_material EXAMPLE example_materials MISSING tile)

        # The materials example's scene on the fake device, what run is given (the message sink and the cache file),
        # and, on a real device and labelled gpu, what its material outputs.
        example_add_scene_tests(example_materials_tests
            EXAMPLE example_materials
            SOURCES tests/materials_tests.cpp tests/tile_material_tests.cpp materials/materials.cpp
            DEFINITIONS NGEN_TEST_TILE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_materials_shaders/tile.spv"
            GPU_TESTS "TileMaterial*"
        )

        # The mesh example's scene on the fake device and, on a real device and labelled gpu, what its material
        # outputs.
        example_add_scene_tests(example_mesh_tests
            EXAMPLE example_mesh
            SOURCES tests/mesh_tests.cpp tests/mesh_material_tests.cpp mesh/mesh.cpp sprites/sprites.cpp
            DEFINITIONS NGEN_TEST_MESH_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_mesh_shaders/mesh.spv"
            GPU_TESTS "MeshMaterial*"
        )

        example_add_missing_file_test(example_instances_missing_material EXAMPLE example_instances MISSING cube)

        # The instances example's scene on the fake device and, on a real device and labelled gpu, what its material
        # outputs.
        example_add_scene_tests(example_instances_tests
            EXAMPLE example_instances
            SOURCES tests/instances_tests.cpp tests/cube_material_tests.cpp instances/instances.cpp
            DEFINITIONS NGEN_TEST_CUBE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_instances_shaders/cube.spv"
            GPU_TESTS "CubeMaterial*"
        )

        # Each of the post effects example's two files missing while the other is beside it.
        example_add_missing_file_test(example_post_effects_missing_material
            EXAMPLE example_post_effects MISSING glow PRESENT post_effects)
        example_add_missing_file_test(example_post_effects_missing_shader
            EXAMPLE example_post_effects MISSING post_effects PRESENT glow)

        # The post effects example's scene on the fake device and, on a real device and labelled gpu, what its effects'
        # shaders and its material output.
        example_add_scene_tests(example_post_effects_tests
            EXAMPLE example_post_effects
            SOURCES tests/post_effects_tests.cpp tests/post_effects_shader_tests.cpp
                post_effects/post_effects.cpp sprites/sprites.cpp
            DEFINITIONS
                NGEN_TEST_GLOW_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_shaders/glow.spv"
                NGEN_TEST_POST_EFFECTS_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_shaders/post_effects.spv"
            GPU_TESTS "PostEffectsShader*"
        )

        example_add_missing_file_test(example_photometric_missing_material EXAMPLE example_photometric MISSING ivory)

        # The photometric example's scene on the fake device and, on a real device and labelled gpu, what its material
        # outputs.
        example_add_scene_tests(example_photometric_tests
            EXAMPLE example_photometric
            SOURCES tests/photometric_tests.cpp tests/ivory_material_tests.cpp photometric/photometric.cpp
            DEFINITIONS NGEN_TEST_IVORY_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_photometric_shaders/ivory.spv"
            GPU_TESTS "IvoryMaterial*"
        )

        example_add_missing_file_test(example_upscaled_missing_material EXAMPLE example_upscaled MISSING die)
        # The material is missing too: the arguments are read first, so the wrong one is what is reported.
        add_test(NAME example_upscaled_wrong_argument
            COMMAND ${CMAKE_COMMAND}
                -DEXAMPLE=$<TARGET_FILE:example_upscaled>
                "-DARGUMENTS=--samples 3"
                "-DEXPECTED=--samples takes 1, 2, 4 or 8: got '3'"
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/example_upscaled_wrong_argument_cwd
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
        )

        # The upscaled example's arguments, render size and scene on the fake device and, on a real device and labelled
        # gpu, what its material outputs.
        example_add_scene_tests(example_upscaled_tests
            EXAMPLE example_upscaled
            SOURCES tests/upscaled_tests.cpp tests/die_material_tests.cpp upscaled/upscaled.cpp sprites/sprites.cpp
            DEFINITIONS NGEN_TEST_DIE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_upscaled_shaders/die.spv"
            GPU_TESTS "DieMaterial*"
        )

        # That run turns material reloading on: a scene of the test's own with a material, run on a real device. It
        # skips in a configuration that does not reload. The timeout ends a run that stops drawing before its deadline.
        if (TARGET ngen::material_reload)
            add_executable(example_run_reload_tests tests/run_reload_tests.cpp)
            # For the materials example's compiled material, its layout header and its source.
            add_dependencies(example_run_reload_tests example_materials)
            get_target_property(layoutDirectories example_materials INCLUDE_DIRECTORIES)
            target_include_directories(example_run_reload_tests PRIVATE ${layoutDirectories})
            target_link_libraries(example_run_reload_tests PRIVATE example_support GTest::gtest_main)
            ngen_use_material_reload(example_run_reload_tests)
            target_compile_definitions(example_run_reload_tests PRIVATE
                NGEN_TEST_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
                NGEN_TEST_TILE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_materials_shaders/tile.spv")
            example_copy_runtime_dlls(example_run_reload_tests)
            gtest_discover_tests(example_run_reload_tests PROPERTIES LABELS gpu TIMEOUT 60)
        endif()

        # The heap allocations of a warmed-up frame of three scenes, on a real device. Windows alone, because on macOS
        # the driver's own allocations go through the same operator new, and run in RelWithDebInfo only.
        if (WIN32)
            add_executable(example_allocation_tests tests/allocation_tests.cpp instances/instances.cpp mesh/mesh.cpp
                post_effects/post_effects.cpp sprites/sprites.cpp)
            add_dependencies(example_allocation_tests example_instances example_mesh example_post_effects)
            foreach (example example_instances example_mesh example_post_effects)
                # Its materials' layout headers, which the scene's source includes.
                get_target_property(layoutDirectories ${example} INCLUDE_DIRECTORIES)
                target_include_directories(example_allocation_tests PRIVATE ${layoutDirectories})
            endforeach()
            target_link_libraries(example_allocation_tests PRIVATE example_support GTest::gtest_main)
            # The folder that holds every module, whichever project was configured, for naming where an allocation is made.
            cmake_path(GET NGEN_CMAKE_DIRECTORY PARENT_PATH ngenDirectory)
            target_compile_definitions(example_allocation_tests PRIVATE
                NGEN_TEST_SOURCE_DIR="${ngenDirectory}"
                NGEN_TEST_CUBE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_instances_shaders/cube.spv"
                NGEN_TEST_MESH_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_mesh_shaders/mesh.spv"
                NGEN_TEST_GLOW_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_shaders/glow.spv"
                NGEN_TEST_POST_EFFECTS_SHADER_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_post_effects_shaders/post_effects.spv")
            example_copy_runtime_dlls(example_allocation_tests)
            # add_test rather than gtest_discover_tests, which cannot keep a test to one configuration. A filter that
            # matches nothing passes on its own, so it is made to fail.
            foreach (scene Instances Mesh PostEffects)
                set(test ExampleAllocations.${scene}FrameStaysWithinItsLimit)
                add_test(NAME ${test} COMMAND example_allocation_tests --gtest_filter=${test}
                    CONFIGURATIONS RelWithDebInfo)
                set_tests_properties(${test} PROPERTIES LABELS "gpu;allocation" FAIL_REGULAR_EXPRESSION "Running 0 tests")
            endforeach()
        endif()
    endif()
endif()
