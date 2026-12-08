add_executable(collections_module_tests collections.t.cpp)
target_link_libraries(collections_module_tests PRIVATE pycollections GTest::gtest_main)
add_test(NAME collections_module_tests COMMAND $<TARGET_FILE:collections_module_tests>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(collections_harness collections_harness.cpp)
    target_link_libraries(collections_harness PRIVATE pycollections)
    add_test(NAME differential_collections
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_collections.py $<TARGET_FILE:collections_harness>)
endif()
