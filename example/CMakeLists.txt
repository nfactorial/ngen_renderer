# example_frame_step: what the frame loop does after each render, a pure function with no SDL so a test can link it alone.
add_library(example_frame_step STATIC support/frame_step.cpp)
target_include_directories(example_frame_step PUBLIC support)
target_link_libraries(example_frame_step PUBLIC ngen::platform ngen::renderer)

# example_support: SDL start-up, the window, device and renderer, the frame loop, failure reporting, shader loading,
# shutdown, the saved pipeline cache, and the geometry and matrix helpers, shared by every example. Each example
# executable supplies only its scene.
add_library(example_support STATIC support/run.cpp support/failure.cpp support/shader.cpp support/geometry.cpp
    support/matrix.cpp support/message_sink.cpp support/pipeline_cache_file.cpp)
target_link_libraries(example_support PUBLIC example_frame_step ngen::platform_sdl ngen::renderer ngen::rhi_vulkan)

# Compiles a Slang shader to SPIR-V next to <target>'s executable (or into the APK's assets on Android), where the
# example loads it from (shaders/<name>.spv, relative to the working directory).
function(example_add_shader target name)
    set(output ${CMAKE_CURRENT_BINARY_DIR}/${target}_shaders/${name}.spv)
    ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/${name}.slang ${output})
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
    add_custom_target(${target}_shaders DEPENDS ${copy})
    add_dependencies(${target} ${target}_shaders)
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

    # A shared SDL3 needs its DLL next to the executable on Windows.
    if (WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            # Skipped when there are no DLLs (e.g. SDL3 built statically).
            COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:${target}>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:${target}>;$<TARGET_FILE_DIR:${target}>>"
            COMMAND_EXPAND_LISTS
        )
    endif()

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

# The sprites, mesh and materials examples are not built for Android: the APK packages the triangle only.
if (NOT ANDROID)
    add_executable(example_sprites sprites/main.cpp sprites/sprites.cpp)
    example_configure(example_sprites)

    # The mesh example draws the sprites over its cube, so it compiles the sprites' scene too.
    add_executable(example_mesh mesh/main.cpp mesh/mesh.cpp mesh/projection.cpp sprites/sprites.cpp)
    example_configure(example_mesh)
    example_add_material(example_mesh mesh mesh/mesh_material.slang)

    # The materials example places its camera with the mesh example's projection.
    add_executable(example_materials materials/main.cpp materials/materials.cpp mesh/projection.cpp)
    example_configure(example_materials)
    example_add_material(example_materials tile materials/tile_material.slang)
endif()

# With the compiled shader (the triangle's) or material (the mesh's or the materials') missing, the example reports it
# and exits with status 1, printing nothing to stdout.
# Each example, run and closed, exits with status 0 and prints nothing: that needs a GPU and a window, so it is checked by
# running them (the human check), not here.
if (NGEN_BUILD_TESTS)
    add_executable(example_support_tests tests/frame_step_tests.cpp tests/projection_tests.cpp mesh/projection.cpp)
    target_include_directories(example_support_tests PRIVATE mesh)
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
            materials/materials.cpp mesh/projection.cpp)
        # The material and its layout header are example_materials' build outputs.
        add_dependencies(example_materials_tests example_materials)
        target_include_directories(example_materials_tests PRIVATE
            materials
            ${CMAKE_CURRENT_BINARY_DIR}/example_materials_layout
            ${PROJECT_SOURCE_DIR}/ngen_renderer/tests
            ${PROJECT_SOURCE_DIR}/ngen_rhi_vulkan/source
            ${PROJECT_SOURCE_DIR}/ngen_rhi_vulkan/tests
        )
        target_link_libraries(example_materials_tests PRIVATE
            example_support Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator GTest::gtest_main)
        target_compile_definitions(example_materials_tests PRIVATE
            NGEN_TEST_TILE_MATERIAL_PATH="${CMAKE_CURRENT_BINARY_DIR}/example_materials_shaders/tile.spv"
        )
        if (WIN32)
            add_custom_command(TARGET example_materials_tests POST_BUILD
                COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:example_materials_tests>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:example_materials_tests>;$<TARGET_FILE_DIR:example_materials_tests>>"
                COMMAND_EXPAND_LISTS
            )
        endif()
        gtest_discover_tests(example_materials_tests TEST_FILTER "TileMaterial*" PROPERTIES LABELS gpu)
        gtest_discover_tests(example_materials_tests TEST_FILTER "-TileMaterial*")
    endif()
endif()
