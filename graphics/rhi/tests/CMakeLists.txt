# Spec: rhi. Behaviour changes go through it.

# Replaces the global operator new and delete of a test program that links it, to count its allocations. An object
# library, so that the replacements are linked in rather than left for the linker to find.
add_library(ngen_allocation_counter OBJECT allocation_counter.cpp)
target_include_directories(ngen_allocation_counter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(ngen_rhi_tests
    binding_state_tests.cpp
    command_state_tests.cpp
    descriptions_tests.cpp
    fake_device_tests.cpp
    handle_tests.cpp
    retiring_pool_tests.cpp
)

target_link_libraries(ngen_rhi_tests PRIVATE
    ngen::rhi
    ngen_allocation_counter
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(ngen_rhi_tests)
