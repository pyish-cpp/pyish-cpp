add_executable(logging_tests logging.t.cpp)
target_link_libraries(logging_tests PRIVATE pylogging GTest::gtest_main)
add_test(NAME logging_tests COMMAND $<TARGET_FILE:logging_tests>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(logging_harness logging_harness.cpp)
    target_link_libraries(logging_harness PRIVATE pylogging pyjson)
    add_test(NAME differential_logging
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_logging.py $<TARGET_FILE:logging_harness>)
endif()
