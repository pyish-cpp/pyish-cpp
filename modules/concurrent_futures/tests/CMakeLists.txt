add_executable(concurrent_futures_tests futures.t.cpp)
target_link_libraries(concurrent_futures_tests PRIVATE pyconcurrent_futures GTest::gtest_main)
add_test(NAME concurrent_futures_tests COMMAND $<TARGET_FILE:concurrent_futures_tests>)

# Against CPython's concurrent.futures.Future: random sequences of calls.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(futures_harness futures_harness.cpp)
    target_link_libraries(futures_harness PRIVATE pyconcurrent_futures)
    add_test(NAME differential_concurrent_futures
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_futures.py $<TARGET_FILE:futures_harness>)
endif()
