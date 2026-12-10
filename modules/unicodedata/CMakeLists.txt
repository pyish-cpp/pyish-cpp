# Python's unicodedata (normalization), with Python 3.14's data: Unicode 16.0.0.
pyish_add_library(pyunicodedata unicodedata
    src/unicodedata.cpp
    src/unicodedata_tables.cpp
)

target_link_libraries(pyunicodedata PUBLIC pyish)

target_include_directories(pyunicodedata
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyunicodedata PROPERTIES
    OUTPUT_NAME "pyish-unicodedata"
)

install(TARGETS pyunicodedata
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/unicodedata.h
    DESTINATION include/pyish
)

pyish_module_extras()
