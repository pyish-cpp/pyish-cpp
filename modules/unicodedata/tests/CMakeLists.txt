add_executable(unicodedata_tests unicodedata.t.cpp)
target_link_libraries(unicodedata_tests PRIVATE pyunicodedata GTest::gtest_main)
add_test(NAME unicodedata_tests COMMAND $<TARGET_FILE:unicodedata_tests>)

# Against CPython over every code point and many sequences: the Python must have the same
# Unicode version as the tables (3.14 for 16.0.0); with another the test is skipped.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(unicodedata_harness unicodedata_harness.cpp)
    target_link_libraries(unicodedata_harness PRIVATE pyunicodedata)
    add_test(NAME differential_unicodedata
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_unicodedata.py $<TARGET_FILE:unicodedata_harness>)
    set_tests_properties(differential_unicodedata PROPERTIES SKIP_RETURN_CODE 77)
endif()
