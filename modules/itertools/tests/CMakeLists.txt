add_executable(itertools_tests
    itertools.t.cpp
)

target_link_libraries(itertools_tests PRIVATE
    pyitertools
    GTest::gtest_main
)

add_test(NAME itertools_tests COMMAND $<TARGET_FILE:itertools_tests>)
