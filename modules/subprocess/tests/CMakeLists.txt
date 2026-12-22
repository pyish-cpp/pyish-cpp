add_executable(subprocess_tests subprocess.t.cpp)
target_link_libraries(subprocess_tests PRIVATE pysubprocess GTest::gtest_main)
add_test(NAME subprocess_tests COMMAND $<TARGET_FILE:subprocess_tests>)

# Against CPython's subprocess: the same children started by both.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(subprocess_harness subprocess_harness.cpp)
    target_link_libraries(subprocess_harness PRIVATE pysubprocess)
    add_test(NAME differential_subprocess
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_subprocess.py $<TARGET_FILE:subprocess_harness>)
endif()
