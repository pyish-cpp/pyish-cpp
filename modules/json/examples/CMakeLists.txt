add_executable(json_examples json_examples.cpp)
target_link_libraries(json_examples PRIVATE pyjson)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME json_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/json_examples.cpp
                $<TARGET_FILE:json_examples>)
endif()
