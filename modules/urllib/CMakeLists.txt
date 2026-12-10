# Python's urllib.parse.
pyish_add_library(pyurllib urllib
    src/parse.cpp
)

target_link_libraries(pyurllib PUBLIC pyish)

# The header is <pyish/urllib/parse.h>.
target_include_directories(pyurllib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyurllib PROPERTIES
    OUTPUT_NAME "pyish-urllib"
)

install(TARGETS pyurllib
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/urllib/parse.h
    DESTINATION include/pyish/urllib
)

pyish_module_extras()
