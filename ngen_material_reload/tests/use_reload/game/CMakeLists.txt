# Spec: material-reload. Behaviour changes go through it.
# Programs and libraries in a folder beside ngen's, each given to ngen_use_material_reload and to nothing else of the
# reload library's: a program, one whose reloading code is in a static library, and a library of each other kind.
add_executable(game main.cpp reloading.cpp)
add_library(gameplay STATIC reloading.cpp)
add_executable(split_game main.cpp)
target_link_libraries(split_game PRIVATE gameplay)
add_library(shared_gameplay SHARED reloading.cpp)
add_library(plugin MODULE reloading.cpp)

set(targets game gameplay split_game shared_gameplay plugin)
foreach (target IN LISTS targets)
    target_link_libraries(${target} PRIVATE ngen::renderer)
    ngen_use_material_reload(${target})
    # A folder of each target's own, so that one's copy of Slang's libraries is not taken for another's.
    set(folder ${CMAKE_BINARY_DIR}/out/${target}/$<CONFIG>)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${folder}
        LIBRARY_OUTPUT_DIRECTORY ${folder}
        ARCHIVE_OUTPUT_DIRECTORY ${folder})
endforeach()
add_custom_target(everything)
add_dependencies(everything ${targets})
