add_executable(urllib_examples urllib_examples.cpp)
target_link_libraries(urllib_examples PRIVATE pyurllib)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME urllib_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/urllib_examples.cpp
                $<TARGET_FILE:urllib_examples>)
endif()
