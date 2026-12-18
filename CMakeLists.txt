cmake_minimum_required(VERSION 3.24)

project(ngen_audio LANGUAGES CXX)

option(NGEN_BUILD_TESTS "Build the unit tests." ON)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(cmake/dependencies.cmake)

if (NGEN_BUILD_TESTS)
    enable_testing()
endif()

add_library(ngen_audio STATIC
    source/bank/bank_store.cpp
    source/bank/sound_decoder.cpp
    source/bank/sound_stream.cpp
    source/device/audio_device.cpp
    source/device/device_impl.cpp
    source/device/miniaudio_backend.cpp
    source/miniaudio_impl.cpp
    source/mixer/mixer.cpp
    source/mixer/stream_buffer.cpp
    source/worker/worker.cpp
)
add_library(ngen::audio ALIAS ngen_audio)

target_include_directories(ngen_audio
    PUBLIC include
    PRIVATE source
)
# miniaudio is an implementation detail: its headers stay off the public include path.
target_include_directories(ngen_audio SYSTEM PRIVATE ${miniaudio_SOURCE_DIR})
target_link_libraries(ngen_audio PUBLIC ngen::core)

if (NGEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
