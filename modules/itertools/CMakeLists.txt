add_library(itertools SHARED
    src/itertools.cpp
)

target_link_libraries(itertools PUBLIC pyish)

target_include_directories(itertools
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(itertools PROPERTIES
    OUTPUT_NAME "pyish-itertools"
)

install(TARGETS itertools
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/itertools.h
    DESTINATION include/pyish
)

add_subdirectory(tests)
add_subdirectory(benchmarks)

add_subdirectory(examples)
