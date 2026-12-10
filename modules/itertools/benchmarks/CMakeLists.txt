add_executable(itertools_benchmarks
    itertools.b.cpp
)

target_link_libraries(itertools_benchmarks PRIVATE
    pyitertools
)
