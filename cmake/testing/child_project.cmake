# Spec: build, material-build. Behaviour changes go through them.
# Included by the test scripts of any module that configure a project of their own: the arguments that configure and
# build it with the main build's generator and tools, and (at the end) helpers that drive one. Reads
# GENERATOR, PLATFORM, TOOLSET, GENERATOR_INSTANCE, MAKE_PROGRAM, CXX_COMPILER and CONFIG, which
# child_project_arguments.cmake gives; each but GENERATOR may be empty, and an empty one is not passed on, so no option
# is left without its value.
set(childConfigureArguments -G "${GENERATOR}")
if (PLATFORM)
    list(APPEND childConfigureArguments -A "${PLATFORM}")
endif()
if (TOOLSET)
    list(APPEND childConfigureArguments -T "${TOOLSET}")
endif()
if (GENERATOR_INSTANCE)
    list(APPEND childConfigureArguments "-DCMAKE_GENERATOR_INSTANCE=${GENERATOR_INSTANCE}")
endif()
if (MAKE_PROGRAM)
    list(APPEND childConfigureArguments "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()
if (CXX_COMPILER)
    list(APPEND childConfigureArguments "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()

set(childBuildArguments)
if (CONFIG)
    list(APPEND childConfigureArguments "-DCMAKE_BUILD_TYPE=${CONFIG}")
    list(APPEND childBuildArguments --config "${CONFIG}")
endif()

# An SDL3 package for SDL3_DIR, for a project that builds nothing of SDL's.
set(SDL3_STUB_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/sdl3_stub")

# The helpers a test script drives its project with. The script sets PROJECT_DIRECTORY (the project's source folder),
# PROJECT_ARGUMENTS (the -D options every configure gives it) and WORK_DIR (the project is built in WORK_DIR/build), and
# sets EXPECT_SPIRV when each target it builds writes <target>.spv there, which then must exist after a successful build
# and not after a failed one.

# Configures the project, setting configureResult and configureOutput. `ARGN` is added to the command.
function(configureProject)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_DIRECTORY}" -B "${WORK_DIR}/build" ${childConfigureArguments}
                ${PROJECT_ARGUMENTS} ${ARGN}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    set(configureResult ${result} PARENT_SCOPE)
    set(configureOutput "${output}" PARENT_SCOPE)
endfunction()

# A macro, so configureOutput reaches its caller.
macro(expectConfigured)
    configureProject(${ARGN})
    if (NOT configureResult EQUAL 0)
        message(FATAL_ERROR "Configuring the project failed:\n${configureOutput}")
    endif()
endmacro()

# Checks that the configured project fetched no `package`, a FetchContent name in lower case.
function(expectNotFetched package)
    file(GLOB fetched "${WORK_DIR}/build/_deps/${package}-*")
    if (fetched)
        message(FATAL_ERROR "The project fetched ${package}: ${fetched}")
    endif()
endfunction()

# Builds the target, setting buildResult and buildOutput.
function(build target)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}/build" ${childBuildArguments} --target ${target}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    set(buildResult ${result} PARENT_SCOPE)
    set(buildOutput "${output}" PARENT_SCOPE)
endfunction()

# A macro, so buildOutput reaches its caller.
macro(expectBuilt target)
    build(${target})
    if (NOT buildResult EQUAL 0)
        message(FATAL_ERROR "Building ${target} failed:\n${buildOutput}")
    endif()
    if (EXPECT_SPIRV AND NOT EXISTS "${WORK_DIR}/build/${target}.spv")
        message(FATAL_ERROR "Building ${target} made no ${target}.spv:\n${buildOutput}")
    endif()
endmacro()

# Runs the built project's tests, which must pass and be at least one. `whose` begins the failure's message:
# "<whose> tests did not pass".
function(expectTestsPass whose)
    execute_process(
        COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${WORK_DIR}/build" -C "${CONFIG}" --no-tests=error
                --output-on-failure
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    if (NOT result EQUAL 0)
        message(FATAL_ERROR "${whose} tests did not pass:\n${output}")
    endif()
endfunction()

# Builds the target, which must fail with an error (the compiler's, slangc's or the reflection check's) matching `pattern`.
function(expectFailure target pattern)
    build(${target})
    if (buildResult EQUAL 0)
        message(FATAL_ERROR "Building ${target} succeeded; it must fail:\n${buildOutput}")
    endif()
    # CMake wraps a message's lines, so compare with the whitespace collapsed.
    string(REGEX REPLACE "[ \n]+" " " flat "${buildOutput}")
    if (NOT flat MATCHES "${pattern}")
        message(FATAL_ERROR "Building ${target} failed without an error matching '${pattern}':\n${buildOutput}")
    endif()
    if (EXPECT_SPIRV AND EXISTS "${WORK_DIR}/build/${target}.spv")
        message(FATAL_ERROR "Building ${target} failed but left ${target}.spv")
    endif()
endfunction()
