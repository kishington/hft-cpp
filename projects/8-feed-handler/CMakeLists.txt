add_library(feed_handler_udp udp_receiver.cpp)
target_compile_features(feed_handler_udp PUBLIC cxx_std_20)
target_include_directories(feed_handler_udp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(feed_handler feed_handler.cpp)
target_link_libraries(feed_handler PRIVATE feed_handler_udp)

add_executable(test_feed_handler test_feed_handler.cpp)
target_link_libraries(test_feed_handler PRIVATE feed_handler_udp)
add_test(NAME feed_handler_tests COMMAND test_feed_handler)

add_executable(bench_feed_handler bench_feed_handler.cpp)
find_package(Threads REQUIRED)
target_link_libraries(bench_feed_handler PRIVATE feed_handler_udp Threads::Threads)

if(HFT_CPP_BUILD_DPDK_FEED_HANDLER)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(DPDK REQUIRED IMPORTED_TARGET libdpdk)
  add_executable(dpdk_feed_handler dpdk_feed_handler.cpp)
  target_link_libraries(dpdk_feed_handler PRIVATE PkgConfig::DPDK)
  target_compile_features(dpdk_feed_handler PRIVATE cxx_std_20)
endif()
