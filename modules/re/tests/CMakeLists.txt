add_executable(re_module_tests re.t.cpp)
target_link_libraries(re_module_tests PRIVATE pyre GTest::gtest_main)
add_test(NAME re_module_tests COMMAND $<TARGET_FILE:re_module_tests>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(re_harness re_harness.cpp)
    target_link_libraries(re_harness PRIVATE pyre)
    add_test(NAME differential_re
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_re.py $<TARGET_FILE:re_harness>)
endif()
