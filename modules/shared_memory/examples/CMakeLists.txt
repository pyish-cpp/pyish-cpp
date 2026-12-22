# The examples share blocks with a helper process, by connection and subprocess.
if(TARGET pyconnection AND TARGET pysubprocess)
    add_executable(shared_memory_examples shared_memory_examples.cpp)
    target_link_libraries(shared_memory_examples PRIVATE pyshared_memory pyconnection pysubprocess)

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME shared_memory_readme_examples
            COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                    ${CMAKE_CURRENT_SOURCE_DIR}/../README.md ${CMAKE_CURRENT_SOURCE_DIR}/shared_memory_examples.cpp
                    $<TARGET_FILE:shared_memory_examples>)
    endif()
endif()
