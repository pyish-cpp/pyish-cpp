# Python's asyncio on C++20 coroutines, with its own event loop (kqueue or epoll).
add_library(pyasyncio SHARED
    src/loop.cpp
)

target_link_libraries(pyasyncio PUBLIC pyish)

target_include_directories(pyasyncio
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyasyncio PROPERTIES
    OUTPUT_NAME "pyish-asyncio"
)

install(TARGETS pyasyncio
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/asyncio.h include/pyish/asyncio.tpp
    DESTINATION include/pyish
)

add_subdirectory(tests)
add_subdirectory(examples)
