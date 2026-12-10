find_package(Python3 COMPONENTS Interpreter)

# The client tests run against tests/server.py.
if(Python3_Interpreter_FOUND)
    add_executable(httpx_tests httpx.t.cpp)
    target_link_libraries(httpx_tests PRIVATE pyhttpx pyurllib pyjson GTest::gtest_main)
    target_compile_definitions(httpx_tests PRIVATE
        PYISH_TEST_SERVER="${CMAKE_CURRENT_SOURCE_DIR}/server.py"
        PYISH_PYTHON="${Python3_EXECUTABLE}")
    add_test(NAME httpx_tests COMMAND $<TARGET_FILE:httpx_tests>)
endif()

# The differential tests need httpx itself: a Python that can import it, given as
# -DPYISH_HTTPX_PYTHON=/path/to/python (a virtualenv's), or the default Python if it has httpx.
add_executable(httpx_url_harness url_harness.cpp)
target_link_libraries(httpx_url_harness PRIVATE pyhttpx pyurllib)
add_executable(httpx_client_harness client_harness.cpp)
target_link_libraries(httpx_client_harness PRIVATE pyhttpx pyjson)
set(PYISH_HTTPX_PYTHON "" CACHE FILEPATH "A Python with httpx installed, for httpx's differential tests")
set(httpx_python "${PYISH_HTTPX_PYTHON}")
if(NOT httpx_python AND Python3_Interpreter_FOUND)
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import httpx" RESULT_VARIABLE no_httpx OUTPUT_QUIET ERROR_QUIET)
    if(no_httpx EQUAL 0)
        set(httpx_python "${Python3_EXECUTABLE}")
    endif()
endif()
if(httpx_python)
    add_test(NAME differential_httpx_urls
        COMMAND ${httpx_python} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_urls.py $<TARGET_FILE:httpx_url_harness>)
    add_test(NAME differential_httpx_client
        COMMAND ${httpx_python} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_client.py $<TARGET_FILE:httpx_client_harness>)
else()
    message(STATUS "httpx: no Python with httpx; set PYISH_HTTPX_PYTHON to run the differential tests")
endif()
