add_executable(asyncio_tests asyncio.t.cpp)
target_link_libraries(asyncio_tests PRIVATE pyasyncio GTest::gtest_main)
add_test(NAME asyncio_tests COMMAND $<TARGET_FILE:asyncio_tests>)
