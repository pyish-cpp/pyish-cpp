# Python's concurrent.futures: Future.
pyish_add_library(pyconcurrent_futures concurrent_futures
    src/futures.cpp
)

target_link_libraries(pyconcurrent_futures PUBLIC pyish)

target_include_directories(pyconcurrent_futures
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyconcurrent_futures PROPERTIES
    OUTPUT_NAME "pyish-concurrent_futures"
)

install(TARGETS pyconcurrent_futures
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/concurrent/futures.h
    DESTINATION include/pyish/concurrent
)

pyish_module_extras()
