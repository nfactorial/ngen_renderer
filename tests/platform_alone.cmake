# Spec: build. Behaviour changes go through it.
# Configures the platform module as a project of its own, where Vulkan cannot be found, builds it and runs its tests.
# Run with: cmake -DNGEN_PLATFORM_DIRECTORY=<platform> -DWORK_DIR=<dir> -DSDL3_PACKAGE=<folder of SDL3Config.cmake>
#           -DGOOGLETEST_SOURCE_DIR=<dir> and child_project_arguments.cmake's -P platform_alone.cmake
file(REMOVE_RECURSE "${WORK_DIR}")

include("${CHILD_PROJECT_SCRIPT}")
unset(ENV{VULKAN_SDK})
set(PROJECT_DIRECTORY "${NGEN_PLATFORM_DIRECTORY}")
set(PROJECT_ARGUMENTS
    -DCMAKE_DISABLE_FIND_PACKAGE_Vulkan=ON
    -DSDL3_DIR=${SDL3_PACKAGE}
    -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=${GOOGLETEST_SOURCE_DIR})

expectConfigured()
# The tests link both of the module's libraries.
expectBuilt(ngen_platform_tests)
execute_process(
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${WORK_DIR}/build" -C "${CONFIG}" --no-tests=error --output-on-failure
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "The platform module's tests did not pass:\n${output}")
endif()
