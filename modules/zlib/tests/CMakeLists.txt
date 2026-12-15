add_executable(zlib_tests zlib.t.cpp)
target_link_libraries(zlib_tests PRIVATE pyzlib GTest::gtest_main)
add_test(NAME zlib_tests COMMAND $<TARGET_FILE:zlib_tests>)

# Against CPython's zlib.crc32: data of every length around the block sizes, running values.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(zlib_harness zlib_harness.cpp)
    target_link_libraries(zlib_harness PRIVATE pyzlib)
    add_test(NAME differential_zlib
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_zlib.py $<TARGET_FILE:zlib_harness>)
endif()
