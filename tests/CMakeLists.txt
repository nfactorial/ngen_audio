add_executable(ngen_audio_tests
    mixer/mixer_allocation_tests.cpp
    mixer/mixer_tests.cpp
    mixer/stream_buffer_tests.cpp
    worker/worker_tests.cpp
)

# The tests reach the implementation headers in source/ as well as the public ones.
target_include_directories(ngen_audio_tests PRIVATE ${PROJECT_SOURCE_DIR}/source)

target_link_libraries(ngen_audio_tests PRIVATE
    ngen::audio
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(ngen_audio_tests)
