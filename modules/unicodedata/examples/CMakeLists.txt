add_executable(unicodedata_examples unicodedata_examples.cpp)
target_link_libraries(unicodedata_examples PRIVATE pyunicodedata)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME unicodedata_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/unicodedata_examples.cpp
                $<TARGET_FILE:unicodedata_examples>)
endif()
