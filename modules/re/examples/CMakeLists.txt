add_executable(re_examples re_examples.cpp)
target_link_libraries(re_examples PRIVATE pyre)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME re_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/re_examples.cpp
                $<TARGET_FILE:re_examples>)
endif()
