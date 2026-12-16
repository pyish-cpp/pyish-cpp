# Differential tests: run pyish operations on many inputs and compare every result with
# CPython. Registered only when a Python 3 interpreter is available.
find_package(Python3 COMPONENTS Interpreter)

if(Python3_Interpreter_FOUND)
    add_executable(differential_int_harness int_harness.cpp)
    target_link_libraries(differential_int_harness PRIVATE pyish)
    add_test(NAME differential_int
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_int.py
                $<TARGET_FILE:differential_int_harness>)

    add_executable(differential_str_harness str_harness.cpp)
    target_link_libraries(differential_str_harness PRIVATE pyish)
    add_test(NAME differential_str
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_str.py
                $<TARGET_FILE:differential_str_harness>)

    if(TARGET pyjson)  # the harness reads its cases with json
        add_executable(differential_format_harness format_harness.cpp)
        target_link_libraries(differential_format_harness PRIVATE pyjson)
        add_test(NAME differential_format
            COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_format.py
                    $<TARGET_FILE:differential_format_harness>)
    endif()

    add_executable(differential_float_harness float_harness.cpp)
    target_link_libraries(differential_float_harness PRIVATE pyish)
    add_test(NAME differential_float
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_float.py
                $<TARGET_FILE:differential_float_harness>)

    add_executable(differential_float_parse_harness float_parse_harness.cpp)
    target_link_libraries(differential_float_parse_harness PRIVATE pyish)
    add_test(NAME differential_float_parse
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_float_parse.py
                $<TARGET_FILE:differential_float_parse_harness>)
    set_tests_properties(differential_float_parse PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(differential_io_harness io_harness.cpp)
    target_link_libraries(differential_io_harness PRIVATE pyish)
    add_test(NAME differential_io
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_io.py
                $<TARGET_FILE:differential_io_harness>)

    add_executable(differential_unicode_harness unicode_harness.cpp)
    target_link_libraries(differential_unicode_harness PRIVATE pyish)
    add_test(NAME differential_unicode
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/check_unicode.py
                $<TARGET_FILE:differential_unicode_harness>)
    # Skipped, not failed, when the Python's Unicode version differs from the tables'.
    set_tests_properties(differential_unicode PROPERTIES SKIP_RETURN_CODE 77)
else()
    message(STATUS "Python 3 not found: skipping differential tests")
endif()
