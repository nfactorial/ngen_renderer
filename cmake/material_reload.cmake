# Spec: material-reload. Behaviour changes go through it.
#
# Finds Slang for ngen_material_reload, when NGEN_BUILD_MATERIAL_RELOAD is on, and gives ngen_copy_slang_runtime. The
# function is global once this file is included, so a project that adds ngen with add_subdirectory can call it.
include_guard(GLOBAL)

if (NGEN_BUILD_MATERIAL_RELOAD)
    # Those of the Vulkan SDK slangc comes from, and no other's.
    find_path(NGEN_SLANG_INCLUDE_DIRECTORY slang.h
              PATHS "$ENV{VULKAN_SDK}/Include/slang" "$ENV{VULKAN_SDK}/include/slang" NO_DEFAULT_PATH
              DOC "The folder of Slang's slang.h")
    find_library(NGEN_SLANG_LIBRARY slang
                 PATHS "$ENV{VULKAN_SDK}/Lib" "$ENV{VULKAN_SDK}/lib" NO_DEFAULT_PATH
                 DOC "Slang's library")
    set(missing "")
    if (NOT NGEN_SLANG_INCLUDE_DIRECTORY)
        list(APPEND missing "slang.h, in include/slang")
    endif()
    if (NOT NGEN_SLANG_LIBRARY)
        list(APPEND missing "the slang library, in lib")
    endif()
    if (missing)
        list(JOIN missing " and " missing)
        message(FATAL_ERROR
            "NGEN_BUILD_MATERIAL_RELOAD is ON, but the Vulkan SDK (VULKAN_SDK is '$ENV{VULKAN_SDK}') lacks ${missing}. "
            "Install an SDK that has Slang, or configure with -DNGEN_BUILD_MATERIAL_RELOAD=OFF.")
    endif()
endif()

# ngen_copy_slang_runtime(<target>)
# On Windows, makes a build of <target>, a program that links ngen::material_reload, copy the libraries Slang runs with
# beside it when they differ. All three are needed: without slang-glslang.dll Slang gives unoptimised SPIR-V and no error.
# Elsewhere it does nothing, because the program finds them through its build's run path.
function(ngen_copy_slang_runtime target)
    if (NOT NGEN_BUILD_MATERIAL_RELOAD)
        message(FATAL_ERROR "ngen_copy_slang_runtime(${target}) needs NGEN_BUILD_MATERIAL_RELOAD to be ON")
    endif()
    if (WIN32)
        cmake_path(GET NGEN_SLANG_LIBRARY PARENT_PATH libraryDirectory)
        cmake_path(SET runtimeDirectory NORMALIZE "${libraryDirectory}/../Bin")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${runtimeDirectory}/slang.dll ${runtimeDirectory}/slang-compiler.dll
                    ${runtimeDirectory}/slang-glslang.dll $<TARGET_FILE_DIR:${target}>
            VERBATIM
        )
    endif()
endfunction()
