pyish_add_library(pyitertools itertools
    src/itertools.cpp
)

target_link_libraries(pyitertools PUBLIC pyish)

target_include_directories(pyitertools
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyitertools PROPERTIES
    OUTPUT_NAME "pyish-itertools"
)

install(TARGETS pyitertools
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/itertools.h
    DESTINATION include/pyish
)

pyish_module_extras()
