# Spec: build. Behaviour changes go through it.
# NGEN_CHILD_PROJECT_ARGUMENTS: what a test gives a script that configures a project of its own, which includes
# CHILD_PROJECT_SCRIPT (child_project.cmake) and builds with this build's generator and tools.
set(NGEN_CHILD_PROJECT_ARGUMENTS
    -DCHILD_PROJECT_SCRIPT=${CMAKE_CURRENT_LIST_DIR}/child_project.cmake
    -DGENERATOR=${CMAKE_GENERATOR}
    -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
    -DTOOLSET=${CMAKE_GENERATOR_TOOLSET}
    -DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}
    -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DCONFIG=$<CONFIG>
)
