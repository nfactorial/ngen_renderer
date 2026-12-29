# Spec: material-reload. Behaviour changes go through it.
# A program in a folder beside ngen's. It links nothing, so that the test builds no more than it needs.
add_executable(game main.cpp)
set_target_properties(game PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/$<0:>)
if (TARGET ngen::material_reload)
    message(STATUS "game: ngen::material_reload is built")
    ngen_copy_slang_runtime(game)
else()
    message(STATUS "game: ngen::material_reload is not built")
endif()
