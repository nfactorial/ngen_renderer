# Spec: build. Behaviour changes go through it.
# What a project gets when it configures or adds one of ngen's modules, several, or the root: each test configures such
# a project. They have the packages this build already has, so they need no network.
include(${NGEN_CMAKE_DIRECTORY}/testing/child_project_arguments.cmake)

include(FetchContent)
FetchContent_GetProperties(VulkanMemoryAllocator SOURCE_DIR vmaSource)
FetchContent_GetProperties(googletest SOURCE_DIR googletestSource)
# The SDL3 this build found, or the one it fetched, whose build folder is an SDL3 package too.
if (SDL3_DIR)
    set(sdl3Package ${SDL3_DIR})
else()
    FetchContent_GetProperties(SDL3 BINARY_DIR sdl3Package)
endif()
set(packageFolders vmaSource googletestSource sdl3Package)
if (NGEN_BUILD_AUDIO)
    FetchContent_GetProperties(miniaudio SOURCE_DIR miniaudioSource)
    list(APPEND packageFolders miniaudioSource)
endif()
# An empty folder given to a project would make it download the package, and say nothing.
foreach (folder IN LISTS packageFolders)
    if (NOT ${folder})
        message(FATAL_ERROR "ngen's tests have no ${folder} for the projects they configure")
    endif()
endforeach()

add_test(NAME ModuleBuild.PlatformConfiguredAloneBuildsAndPassesItsTestsWithoutVulkan
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_PLATFORM_DIRECTORY=${ngen_platform_SOURCE_DIR}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/platform_alone
        -DSDL3_PACKAGE=${sdl3Package}
        -DGOOGLETEST_SOURCE_DIR=${googletestSource}
        ${NGEN_CHILD_PROJECT_ARGUMENTS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/platform_alone.cmake
)
add_test(NAME ModuleBuild.ProgramOfAProjectThatAddsOnlyGraphicsLinksPlatformSdlAndRhiVulkan
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_GRAPHICS_DIRECTORY=${ngen_graphics_SOURCE_DIR}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/graphics_alone
        -DSDL3_PACKAGE=${sdl3Package}
        -DVMA_SOURCE_DIR=${vmaSource}
        -DSLANGC=${SLANGC_EXECUTABLE}
        ${NGEN_CHILD_PROJECT_ARGUMENTS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/graphics_alone.cmake
)
add_test(NAME ModuleBuild.RootWithoutGraphicsNeedsAndFetchesNoPackage
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_ROOT_DIRECTORY=${ngen_SOURCE_DIR}
        -DWITH_TESTS=OFF
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/without_graphics/no_tests
        ${NGEN_CHILD_PROJECT_ARGUMENTS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/without_graphics.cmake
)
add_test(NAME ModuleBuild.RootWithoutGraphicsBuildsAndPassesCoresTests
    COMMAND ${CMAKE_COMMAND}
        -DNGEN_ROOT_DIRECTORY=${ngen_SOURCE_DIR}
        -DWITH_TESTS=ON
        -DGOOGLETEST_SOURCE_DIR=${googletestSource}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/without_graphics/with_tests
        ${NGEN_CHILD_PROJECT_ARGUMENTS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/without_graphics.cmake
)

if (NGEN_BUILD_AUDIO)
    add_test(NAME ModuleBuild.ProgramOfAProjectThatAddsOnlyAudioBuildsWithoutVulkanOrSdl3
        COMMAND ${CMAKE_COMMAND}
            -DNGEN_AUDIO_DIRECTORY=${ngen_audio_SOURCE_DIR}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/audio_alone
            -DMINIAUDIO_SOURCE_DIR=${miniaudioSource}
            ${NGEN_CHILD_PROJECT_ARGUMENTS}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/audio_alone.cmake
    )
    add_test(NAME ModuleBuild.RootWithoutGraphicsStillBuildsAudio
        COMMAND ${CMAKE_COMMAND}
            -DNGEN_ROOT_DIRECTORY=${ngen_SOURCE_DIR}
            -DWITH_TESTS=OFF
            -DMINIAUDIO_SOURCE_DIR=${miniaudioSource}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/without_graphics/audio
            ${NGEN_CHILD_PROJECT_ARGUMENTS}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/without_graphics.cmake
    )
endif()

# What is added, in order; whether NGEN_BUILD_TESTS and NGEN_BUILD_EXAMPLES are given as ON, or not at all; the test.
set(entries
         "core|OFF|CoreAddedWithNoOptionGivesItsLibraryAlone"
         "platform|OFF|PlatformAddedWithNoOptionGivesItsLibrariesAlone"
         "graphics|OFF|GraphicsAddedWithNoOptionGivesTheLibrariesAlone"
         "root|OFF|RootAddedWithNoOptionGivesTheLibrariesAlone"
         "graphics,platform|OFF|GraphicsThenPlatformDefinesEachTargetOnce"
         "platform,graphics|OFF|PlatformThenGraphicsDefinesEachTargetOnce"
         "platform,root|OFF|PlatformThenRootDefinesEachTargetOnce"
         "graphics,root|OFF|GraphicsThenRootDefinesEachTargetOnce"
         "core,graphics|OFF|CoreThenGraphicsDefinesEachTargetOnce"
         "graphics,core|OFF|GraphicsThenCoreDefinesEachTargetOnce"
         "root,platform|OFF|RootThenPlatformDefinesEachTargetOnce"
         "root,graphics|OFF|RootThenGraphicsDefinesEachTargetOnce"
         "graphics|ON|GraphicsAddedWithItsTestsHasNoneOfTheModulesItNeeds")
if (NGEN_BUILD_AUDIO)
    list(APPEND entries
         "audio|OFF|AudioAddedWithNoOptionGivesItsLibraryAlone"
         "audio,graphics|OFF|AudioThenGraphicsDefinesEachTargetOnce"
         "graphics,audio|OFF|GraphicsThenAudioDefinesEachTargetOnce"
         "audio,root|OFF|AudioThenRootDefinesEachTargetOnce"
         "root,audio|OFF|RootThenAudioDefinesEachTargetOnce"
         "audio|ON|AudioAddedWithItsTestsHasNoneOfTheModulesItNeeds")
endif()
# The root again with its audio module off, which is what every root above has when this build has audio off.
list(APPEND entries "root|OFF|RootAddedWithAudioOffHasNoAudio|OFF")

foreach (entry IN LISTS entries)
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 added)
    list(GET entry 1 withTests)
    list(GET entry 2 name)
    set(withAudio ${NGEN_BUILD_AUDIO})
    list(LENGTH entry length)
    if (length GREATER 3)
        list(GET entry 3 withAudio)
    endif()
    add_test(NAME ModuleBuild.${name}
        COMMAND ${CMAKE_COMMAND}
            -DADDED=${added}
            -DWITH_TESTS=${withTests}
            -DWITH_AUDIO=${withAudio}
            -DNGEN_ROOT_DIRECTORY=${ngen_SOURCE_DIR}
            -DNGEN_CORE_DIRECTORY=${ngen_core_SOURCE_DIR}
            -DNGEN_PLATFORM_DIRECTORY=${ngen_platform_SOURCE_DIR}
            -DNGEN_GRAPHICS_DIRECTORY=${ngen_graphics_SOURCE_DIR}
            -DNGEN_AUDIO_DIRECTORY=${ngen_audio_SOURCE_DIR}
            -DMINIAUDIO_SOURCE_DIR=${miniaudioSource}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/added_modules/${name}
            -DVMA_SOURCE_DIR=${vmaSource}
            -DGOOGLETEST_SOURCE_DIR=${googletestSource}
            -DSLANGC=${SLANGC_EXECUTABLE}
            ${NGEN_CHILD_PROJECT_ARGUMENTS}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/added_modules.cmake
    )
endforeach()
