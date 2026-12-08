add_executable(time_tests time.t.cpp)
target_link_libraries(time_tests PRIVATE pytime GTest::gtest_main)
add_test(NAME time_tests COMMAND $<TARGET_FILE:time_tests>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(time_harness time_harness.cpp)
    target_link_libraries(time_harness PRIVATE pytime)
    add_test(NAME differential_time
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_time.py $<TARGET_FILE:time_harness>)
endif()
