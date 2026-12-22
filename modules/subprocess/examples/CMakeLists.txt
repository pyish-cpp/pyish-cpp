add_executable(subprocess_examples subprocess_examples.cpp)
target_link_libraries(subprocess_examples PRIVATE pysubprocess)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME subprocess_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/subprocess_examples.cpp
                $<TARGET_FILE:subprocess_examples>)
endif()
