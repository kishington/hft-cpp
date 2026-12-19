add_executable(test_types test_types.cpp)
target_link_libraries(test_types PRIVATE hft_tick2trade)

add_executable(test_market_data test_market_data.cpp)
target_link_libraries(test_market_data PRIVATE hft_tick2trade)

add_test(NAME tick_types_tests COMMAND test_types)
add_test(NAME tick_market_data_tests COMMAND test_market_data)
