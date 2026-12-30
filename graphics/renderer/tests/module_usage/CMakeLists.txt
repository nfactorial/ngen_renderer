# Spec: material-build. Behaviour changes go through it.
# Configured by module_usage.cmake, which gives CASE: calls ngen_compile_slang_module wrongly, so configure must stop.
cmake_minimum_required(VERSION 3.24)
project(ngen_module_usage_test LANGUAGES NONE)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/materials.cmake)

if (CASE STREQUAL "no_output")
    ngen_compile_slang_module(a.slang)
elseif (CASE STREQUAL "extra_argument")
    ngen_compile_slang_module(a.slang OUTPUT a.slang-module extra)
endif()
