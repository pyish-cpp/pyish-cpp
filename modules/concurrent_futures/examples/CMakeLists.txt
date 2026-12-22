add_executable(concurrent_futures_examples concurrent_futures_examples.cpp)
target_link_libraries(concurrent_futures_examples PRIVATE pyconcurrent_futures)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME concurrent_futures_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/concurrent_futures_examples.cpp
                $<TARGET_FILE:concurrent_futures_examples>)
endif()
