pyish_add_library(pycollections collections
    src/collections.cpp
)

target_link_libraries(pycollections PUBLIC pyish)

# The header is <pyish/collections.h>.
target_include_directories(pycollections
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pycollections PROPERTIES
    OUTPUT_NAME "pyish-collections"
)

install(TARGETS pycollections
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/collections.h
    DESTINATION include/pyish
)
install(FILES include/pyish/collections/ordered_table.h
    DESTINATION include/pyish/collections
)

pyish_module_extras()
