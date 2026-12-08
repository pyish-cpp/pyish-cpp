# Build test executable
add_executable(builtins int.t.cpp float.t.cpp bool.t.cpp tuple.t.cpp list.t.cpp dict.t.cpp range.t.cpp slice.t.cpp set.t.cpp bytes.t.cpp object_key.t.cpp builtins.t.cpp iteration.t.cpp numeric.t.cpp)

# Add include directory to pyish library
target_include_directories(builtins PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(builtins PRIVATE pyish GTest::gtest_main)

# Register with CTest
add_test(NAME builtins COMMAND $<TARGET_FILE:builtins>)

# Optional: make test output colorful and verbose
set_tests_properties(builtins PROPERTIES
    ENVIRONMENT "GTEST_COLOR=1"
    OUTPUT_ON_FAILURE TRUE
)
