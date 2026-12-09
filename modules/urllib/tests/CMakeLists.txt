add_executable(urllib_tests parse.t.cpp)
target_link_libraries(urllib_tests PRIVATE pyurllib GTest::gtest_main)
add_test(NAME urllib_tests COMMAND $<TARGET_FILE:urllib_tests>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(urllib_harness parse_harness.cpp)
    target_link_libraries(urllib_harness PRIVATE pyurllib)
    add_test(NAME differential_urllib
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_parse.py $<TARGET_FILE:urllib_harness>)
endif()
