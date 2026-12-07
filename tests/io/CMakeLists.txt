add_executable(io_tests io.t.cpp)
target_link_libraries(io_tests PRIVATE pyish GTest::gtest_main)
add_test(NAME io_tests COMMAND $<TARGET_FILE:io_tests>)
