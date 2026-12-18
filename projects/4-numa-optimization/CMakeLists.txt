find_package(Threads REQUIRED)
find_path(NUMA_INCLUDE_DIR numa.h REQUIRED)
find_library(NUMA_LIBRARY numa REQUIRED)

add_executable(test_numa test_numa.cpp)
target_include_directories(test_numa PRIVATE ${NUMA_INCLUDE_DIR})
target_compile_features(test_numa PRIVATE cxx_std_20)
target_link_libraries(test_numa PRIVATE ${NUMA_LIBRARY} Threads::Threads)
add_test(NAME numa_tests COMMAND test_numa)

add_executable(bench_numa bench_numa.cpp)
target_include_directories(bench_numa PRIVATE ${NUMA_INCLUDE_DIR})
target_compile_features(bench_numa PRIVATE cxx_std_20)
target_link_libraries(bench_numa PRIVATE ${NUMA_LIBRARY} Threads::Threads)
