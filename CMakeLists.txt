cmake_minimum_required(VERSION 3.20)
project(hft-cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(HFT_CPP_NATIVE_OPTIMIZATION
       "Optimize generated code for the CPU building this checkout" OFF)
option(HFT_CPP_BUILD_MESSAGE_QUEUE
       "Build the bounded MPMC message queue experiment" ON)
option(HFT_CPP_BUILD_NUMA_EXPERIMENT
       "Build the NUMA experiment (requires libnuma)" OFF)
option(HFT_CPP_BUILD_DPDK_FEED_HANDLER
       "Build the optional DPDK kernel-bypass feed receiver (requires libdpdk)"
       OFF)

if(HFT_CPP_NATIVE_OPTIMIZATION AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-O3 -march=native -mtune=native)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)

enable_testing()

add_subdirectory(projects/1-cache-optimized-orderbook)
add_subdirectory(projects/2-waitfree-ringbuffer)

if(HFT_CPP_BUILD_MESSAGE_QUEUE)
  add_subdirectory(projects/3-lockfree-message-queue)
endif()

if(HFT_CPP_BUILD_NUMA_EXPERIMENT)
  add_subdirectory(projects/4-numa-optimization)
else()
  message(STATUS
    "Skipping project 4: opt-in NUMA experiment disabled (HFT_CPP_BUILD_NUMA_EXPERIMENT=OFF)")
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i[3-6]86)$")
  add_subdirectory(projects/5-latency-timer)
else()
  message(STATUS
    "Skipping project 5: the RDTSC timer currently supports x86 targets only")
endif()

add_subdirectory(projects/6-cache-optimization)
add_subdirectory(projects/7-branch-prediction)
add_subdirectory(projects/8-feed-handler)
add_subdirectory(tick-to-trade)
