# Spec: material-build. Behaviour changes go through it.
# Included by material_build.cmake and material_parent.cmake: the arguments that configure and build a test's own
# project with the main build's generator and tools. Reads GENERATOR, PLATFORM, TOOLSET, GENERATOR_INSTANCE,
# MAKE_PROGRAM, CXX_COMPILER and CONFIG; each but GENERATOR may be empty, and an empty one is not passed on, so no
# option is left without its value.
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
