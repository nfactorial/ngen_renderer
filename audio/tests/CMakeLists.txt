# Spec: build. Behaviour changes go through it.

add_executable(ngen_audio_tests
    bank/bank_store_tests.cpp
    bank/sound_stream_tests.cpp
    common/test_sound_data.cpp
    device/device_tests.cpp
    device/fake_backend.cpp
    mixer/mixer_allocation_tests.cpp
    mixer/mixer_tests.cpp
    mixer/stream_buffer_tests.cpp
    worker/worker_tests.cpp
)

# The tests reach the implementation headers in source/ as well as the public ones, and share test data from tests/.
target_include_directories(ngen_audio_tests PRIVATE ${PROJECT_SOURCE_DIR}/source ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(ngen_audio_tests PRIVATE
    ngen::audio
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(ngen_audio_tests)

# Tests that play through the system's real output device, labelled `device` so a machine without one
# can leave them out (ctest -LE device).
add_executable(ngen_audio_device_tests
    common/test_sound_data.cpp
    device/audio_device_output_tests.cpp
)
target_include_directories(ngen_audio_device_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ngen_audio_device_tests PRIVATE
    ngen::audio
    GTest::gtest_main
)
gtest_discover_tests(ngen_audio_device_tests PROPERTIES LABELS device)
