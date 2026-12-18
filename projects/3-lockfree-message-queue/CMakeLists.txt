if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.20)
  project(hft_message_queue LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  enable_testing()

  add_library(hft_ringbuffer INTERFACE)
  target_include_directories(hft_ringbuffer INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/../2-waitfree-ringbuffer)
  target_compile_features(hft_ringbuffer INTERFACE cxx_std_20)
endif()

find_package(Threads REQUIRED)

add_executable(test_queue test_queue.cpp)
target_compile_features(test_queue PRIVATE cxx_std_20)
target_link_libraries(test_queue PRIVATE hft_ringbuffer Threads::Threads)
add_test(NAME queue_tests COMMAND test_queue)

add_executable(bench_queue bench_queue.cpp)
target_compile_features(bench_queue PRIVATE cxx_std_20)
target_link_libraries(bench_queue PRIVATE hft_ringbuffer Threads::Threads)
