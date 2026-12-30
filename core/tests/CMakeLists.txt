# Spec: core. Behaviour changes go through it.

add_executable(ngen_core_tests
    error_tests.cpp
    handle_tests.cpp
)

target_link_libraries(ngen_core_tests PRIVATE
    ngen::core
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(ngen_core_tests)
