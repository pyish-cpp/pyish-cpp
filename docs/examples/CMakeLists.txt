# The examples in docs/*.md, built and checked against the documents.
find_package(Python3 COMPONENTS Interpreter)
foreach(name containers io str)
    add_executable(${name}_doc_examples ${name}_examples.cpp)
    target_link_libraries(${name}_doc_examples PRIVATE pyish)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ${name}_doc_examples
            COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                    ${CMAKE_CURRENT_SOURCE_DIR}/../${name}.md ${CMAKE_CURRENT_SOURCE_DIR}/${name}_examples.cpp
                    $<TARGET_FILE:${name}_doc_examples>)
    endif()
endforeach()

add_executable(readme_examples readme_examples.cpp)
target_link_libraries(readme_examples PRIVATE pylogging pyjson)
if(Python3_Interpreter_FOUND)
    add_test(NAME readme_examples
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/check_examples.py
                ${PROJECT_SOURCE_DIR}/README.md ${CMAKE_CURRENT_SOURCE_DIR}/readme_examples.cpp
                $<TARGET_FILE:readme_examples>)
endif()
