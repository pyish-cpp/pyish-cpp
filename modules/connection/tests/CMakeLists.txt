# With subprocess, the tests with helper processes too (the test program is its own helper).
add_executable(connection_tests connection.t.cpp)
target_link_libraries(connection_tests PRIVATE pyconnection GTest::gtest)
if(TARGET pysubprocess)
    target_link_libraries(connection_tests PRIVATE pysubprocess)
    target_compile_definitions(connection_tests PRIVATE PYISH_TEST_SUBPROCESS)
endif()
add_test(NAME connection_tests COMMAND $<TARGET_FILE:connection_tests>)

# Against CPython's multiprocessing.connection: the two talk to each other.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(connection_harness connection_harness.cpp)
    target_link_libraries(connection_harness PRIVATE pyconnection)
    add_test(NAME differential_connection
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_connection.py $<TARGET_FILE:connection_harness>)
endif()
