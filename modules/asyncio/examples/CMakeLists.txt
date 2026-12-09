add_executable(asyncio_examples asyncio_examples.cpp)
target_link_libraries(asyncio_examples PRIVATE pyasyncio)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME asyncio_readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/asyncio_examples.cpp
                $<TARGET_FILE:asyncio_examples>)
endif()
