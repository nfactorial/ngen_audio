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
