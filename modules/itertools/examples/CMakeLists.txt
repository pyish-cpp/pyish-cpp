add_executable(itertools_examples itertools_examples.cpp)
target_link_libraries(itertools_examples PRIVATE pyitertools)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME itertools_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/itertools_examples.cpp
                $<TARGET_FILE:itertools_examples>)
endif()
