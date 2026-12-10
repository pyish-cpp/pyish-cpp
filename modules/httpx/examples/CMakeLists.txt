add_executable(httpx_examples httpx_examples.cpp)
target_link_libraries(httpx_examples PRIVATE pyhttpx pyjson)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME httpx_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/httpx_examples.cpp
                $<TARGET_FILE:httpx_examples>)
endif()
