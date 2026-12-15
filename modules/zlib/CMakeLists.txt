# Python's zlib, the checksum part: crc32.
pyish_add_library(pyzlib zlib
    src/zlib.cpp
)

target_link_libraries(pyzlib PUBLIC pyish)

# The header is <pyish/zlib.h>: a top-level zlib.h would hide the zlib library's <zlib.h>.
target_include_directories(pyzlib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyzlib PROPERTIES
    OUTPUT_NAME "pyish-zlib"
)

install(TARGETS pyzlib
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/zlib.h
    DESTINATION include/pyish
)

pyish_module_extras()
