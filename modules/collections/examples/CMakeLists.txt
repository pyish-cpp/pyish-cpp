add_executable(collections_examples collections_examples.cpp)
target_link_libraries(collections_examples PRIVATE pycollections)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME collections_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/collections_examples.cpp
                $<TARGET_FILE:collections_examples>)
endif()
