# Spec: material-reload. Behaviour changes go through it.
#
# Finds Slang for ngen_material_reload, when NGEN_BUILD_MATERIAL_RELOAD is on, and gives ngen_use_material_reload and
# ngen_copy_slang_runtime. The functions are global once this file is included, so a project that adds ngen with
# add_subdirectory can call them.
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

# ngen_use_material_reload(<target>)
# Links ngen::material_reload to <target>, privately, in every configuration but Release and MinSizeRel, whose programs
# ship. There it defines NGEN_MATERIAL_RELOAD for <target> and, for a program, a shared library or a module, copies
# Slang's libraries beside it as ngen_copy_slang_runtime does. With NGEN_BUILD_MATERIAL_RELOAD off it does nothing, so a
# project calls it with no condition. A game that wants reloading in the other two links ngen::material_reload itself and
# calls ngen_copy_slang_runtime.
function(ngen_use_material_reload target)
    if (NOT NGEN_BUILD_MATERIAL_RELOAD)
        return()
    endif()
    # Decided as each configuration is generated, because one configure may serve several.
    set(reloads "$<NOT:$<CONFIG:Release,MinSizeRel>>")
    target_link_libraries(${target} PRIVATE "$<${reloads}:ngen::material_reload>")
    get_target_property(type ${target} TYPE)
    if (type MATCHES "^(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY)$")
        ngen_copy_slang_runtime_when(${target} "${reloads}")
    endif()
endfunction()

# ngen_copy_slang_runtime(<target>)
# On Windows, makes a build of <target>, a program that links ngen::material_reload, copy the libraries Slang runs with
# beside it when they differ. All three are needed: without slang-glslang.dll Slang gives unoptimised SPIR-V and no error.
# Elsewhere it does nothing, because the program finds them through its build's run path.
function(ngen_copy_slang_runtime target)
    if (NOT NGEN_BUILD_MATERIAL_RELOAD)
        message(FATAL_ERROR "ngen_copy_slang_runtime(${target}) needs NGEN_BUILD_MATERIAL_RELOAD to be ON")
    endif()
    ngen_copy_slang_runtime_when(${target} 1)
endfunction()

# For the two above: the copy, in the configurations for which <condition>, a generator expression, is 1.
function(ngen_copy_slang_runtime_when target condition)
    if (WIN32)
        cmake_path(GET NGEN_SLANG_LIBRARY PARENT_PATH libraryDirectory)
        cmake_path(SET runtimeDirectory NORMALIZE "${libraryDirectory}/../Bin")
        set(copy ${CMAKE_COMMAND} -E copy_if_different
                 ${runtimeDirectory}/slang.dll ${runtimeDirectory}/slang-compiler.dll
                 ${runtimeDirectory}/slang-glslang.dll $<TARGET_FILE_DIR:${target}>)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "$<${condition}:${copy}>"
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
    endif()
endfunction()
