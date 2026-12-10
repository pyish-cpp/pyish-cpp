add_executable(logging_examples logging_examples.cpp)
target_link_libraries(logging_examples PRIVATE pylogging pyjson)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME logging_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/logging_examples.cpp
                $<TARGET_FILE:logging_examples>)
endif()
