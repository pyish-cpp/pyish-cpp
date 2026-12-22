# Python's multiprocessing.connection: messages over pipes and sockets.
pyish_add_library(pyconnection connection
    src/connection.cpp
)

target_link_libraries(pyconnection PUBLIC pyish)

target_include_directories(pyconnection
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyconnection PROPERTIES
    OUTPUT_NAME "pyish-connection"
)

install(TARGETS pyconnection
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/multiprocessing/connection.h include/pyish/multiprocessing/reduction.h
    DESTINATION include/pyish/multiprocessing
)

pyish_module_extras()
