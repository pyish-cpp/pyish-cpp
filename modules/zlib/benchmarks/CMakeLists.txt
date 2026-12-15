add_executable(zlib_benchmarks zlib.b.cpp)
target_link_libraries(zlib_benchmarks PRIVATE pyzlib)
