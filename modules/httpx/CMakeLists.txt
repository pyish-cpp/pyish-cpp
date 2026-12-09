# httpx on libcurl. libcurl is the system's, linked dynamically: macOS ships it, and Linux
# distributions package it (libcurl4-openssl-dev, libcurl-devel), so its security fixes
# arrive with system updates.
find_package(CURL 7.80 REQUIRED)

add_library(pyhttpx SHARED
    src/urls.cpp
    src/models.cpp
    src/transport.cpp
    src/client.cpp
    src/idna_tables.cpp
)

target_link_libraries(pyhttpx
    PUBLIC pyish pyasyncio
    PRIVATE pyurllib json CURL::libcurl
)

# The header is <pyish/httpx.h>.
target_include_directories(pyhttpx
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyhttpx PROPERTIES
    OUTPUT_NAME "pyish-httpx"
)

install(TARGETS pyhttpx
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/httpx.h
    DESTINATION include/pyish
)

add_subdirectory(tests)
add_subdirectory(examples)
add_subdirectory(benchmarks)
