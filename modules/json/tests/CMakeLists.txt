add_executable(json_tests
    json.t.cpp
)

target_link_libraries(json_tests PRIVATE
    pyjson
    GTest::gtest_main
)

add_test(NAME json_tests COMMAND $<TARGET_FILE:json_tests>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_executable(json_dumps_harness dumps_harness.cpp)
    target_link_libraries(json_dumps_harness PRIVATE pyjson)
    add_test(NAME differential_json
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_json.py $<TARGET_FILE:json_dumps_harness>)
endif()
