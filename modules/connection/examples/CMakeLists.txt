# The helper example starts a process, with subprocess.
if(TARGET pysubprocess)
    add_executable(connection_examples connection_examples.cpp)
    target_link_libraries(connection_examples PRIVATE pyconnection pysubprocess)

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME connection_readme_examples
            COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                    ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/connection_examples.cpp
                    $<TARGET_FILE:connection_examples>)
    endif()
endif()
