# With connection and subprocess, the tests with helper processes too (the test program is its
# own helper).
add_executable(shared_memory_tests shared_memory.t.cpp)
target_link_libraries(shared_memory_tests PRIVATE pyshared_memory GTest::gtest)
if(TARGET pyconnection AND TARGET pysubprocess)
    target_link_libraries(shared_memory_tests PRIVATE pyconnection pysubprocess)
    target_compile_definitions(shared_memory_tests PRIVATE PYISH_TEST_HELPERS)
endif()
add_test(NAME shared_memory_tests COMMAND $<TARGET_FILE:shared_memory_tests>)

# Against CPython's shared_memory and send_handle: the two share blocks, both ways.
find_package(Python3 3.13 COMPONENTS Interpreter)  # 3.13: track=False
if(Python3_Interpreter_FOUND AND TARGET pyconnection)
    add_executable(shared_memory_harness shared_memory_harness.cpp)
    target_link_libraries(shared_memory_harness PRIVATE pyshared_memory pyconnection)
    add_test(NAME differential_shared_memory
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_shared_memory.py $<TARGET_FILE:shared_memory_harness>)
endif()
