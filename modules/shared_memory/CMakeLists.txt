# Python's multiprocessing.shared_memory: memory that processes share.
pyish_add_library(pyshared_memory shared_memory
    src/shared_memory.cpp
)

target_link_libraries(pyshared_memory PUBLIC pyish)

target_include_directories(pyshared_memory
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyshared_memory PROPERTIES
    OUTPUT_NAME "pyish-shared_memory"
)

install(TARGETS pyshared_memory
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/multiprocessing/shared_memory.h
    DESTINATION include/pyish/multiprocessing
)

pyish_module_extras()
