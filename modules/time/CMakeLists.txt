add_library(pytime SHARED
    src/time.cpp
)

target_link_libraries(pytime PUBLIC pyish)

# The header is <pyish/time.h>: a top-level time.h would hide the C library's <time.h>.
target_include_directories(pytime
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pytime PROPERTIES
    OUTPUT_NAME "pyish-time"
)

install(TARGETS pytime
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/time.h
    DESTINATION include/pyish
)

add_subdirectory(tests)

add_subdirectory(examples)
