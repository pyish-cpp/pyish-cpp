add_executable(str_benchmarks str.b.cpp)
target_link_libraries(str_benchmarks PRIVATE pyish)

add_executable(io_benchmarks io.b.cpp)
target_link_libraries(io_benchmarks PRIVATE pyish)
