# example_support: SDL start-up, the window, device and renderer, the frame loop, failure reporting, shader loading and
# shutdown, shared by every example. Each example executable supplies only its scene.
add_library(example_support STATIC support/run.cpp support/failure.cpp support/shader.cpp)
target_link_libraries(example_support PUBLIC ngen::platform ngen::renderer ngen::rhi_vulkan ${NGEN_SDL3_TARGET})

# Compiles a Slang shader to SPIR-V next to <target>'s executable (or into the APK's assets on Android), where the
# example loads it from (shaders/<name>.spv, relative to the working directory).
function(example_add_shader target name)
    set(output ${CMAKE_CURRENT_BINARY_DIR}/${target}_shaders/${name}.spv)
    ngen_compile_slang(${CMAKE_CURRENT_SOURCE_DIR}/shaders/${name}.slang ${output})
    add_custom_target(${target}_shaders DEPENDS ${output})
    add_dependencies(${target} ${target}_shaders)

    if (ANDROID)
        # The Gradle project packages the shaders as the APK's assets, from the folder it passes here.
        if (NOT NGEN_ANDROID_ASSETS_DIR)
            message(FATAL_ERROR "An Android build needs NGEN_ANDROID_ASSETS_DIR, the folder packaged as the APK's assets.")
        endif()
        set(destination ${NGEN_ANDROID_ASSETS_DIR}/shaders)
    else()
        set(destination $<TARGET_FILE_DIR:${target}>/shaders)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${destination}
        COMMAND ${CMAKE_COMMAND} -E copy ${output} ${destination}/${name}.spv
        VERBATIM
    )
endfunction()

# Settings every example executable shares.
function(example_configure target)
    target_link_libraries(${target} PRIVATE example_support)

    # Off Android, each main() is the program's own rather than going through SDL's main redirection.
    if (NOT ANDROID)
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

# The sprites example is not built for Android: the APK packages the triangle only.
if (NOT ANDROID)
    add_executable(example_sprites sprites/main.cpp sprites/sprites.cpp)
    example_configure(example_sprites)
endif()

# With the compiled shader missing, example_triangle reports it and exits with status 1, printing nothing to stdout.
# Each example, run and closed, exits with status 0 and prints nothing: that needs a GPU and a window, so it is checked by
# running them (the human check), not here.
if (NGEN_BUILD_TESTS)
    add_test(NAME example_missing_shader
        COMMAND ${CMAKE_COMMAND}
            -DEXAMPLE=$<TARGET_FILE:example_triangle>
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing_shader_cwd
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/missing_shader.cmake
    )
endif()
