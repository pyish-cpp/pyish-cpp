add_executable(httpx_bench_server bench_server.cpp)
add_executable(httpx_benchmarks httpx.b.cpp)
target_link_libraries(httpx_benchmarks PRIVATE pyhttpx)
