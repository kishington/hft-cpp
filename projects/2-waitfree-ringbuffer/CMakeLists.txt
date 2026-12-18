if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.20)
  project(hft_ringbuffer LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  enable_testing()
endif()

if(NOT TARGET hft_ringbuffer)
  add_library(hft_ringbuffer INTERFACE)
  target_include_directories(hft_ringbuffer INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_features(hft_ringbuffer INTERFACE cxx_std_20)
endif()

find_package(Threads REQUIRED)

add_executable(test_ringbuffer test_ringbuffer.cpp)
target_compile_features(test_ringbuffer PRIVATE cxx_std_20)
target_link_libraries(test_ringbuffer PRIVATE Threads::Threads)
add_test(NAME ringbuffer_tests COMMAND test_ringbuffer)

add_executable(bench_ringbuffer bench_ringbuffer.cpp)
target_compile_features(bench_ringbuffer PRIVATE cxx_std_20)
target_link_libraries(bench_ringbuffer PRIVATE Threads::Threads)
