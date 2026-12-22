# Python's subprocess: Popen.
pyish_add_library(pysubprocess subprocess
    src/subprocess.cpp
)

target_link_libraries(pysubprocess PUBLIC pyish)

target_include_directories(pysubprocess
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pysubprocess PROPERTIES
    OUTPUT_NAME "pyish-subprocess"
)

install(TARGETS pysubprocess
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/subprocess.h
    DESTINATION include/pyish
)

pyish_module_extras()
