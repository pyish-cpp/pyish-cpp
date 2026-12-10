# httpx on libcurl. libcurl is the system's, linked dynamically: macOS ships it, and Linux
# distributions package it (libcurl4-openssl-dev, libcurl-devel), so its security fixes
# arrive with system updates.
if(NOT CURL_FOUND)
    find_package(CURL 7.80 REQUIRED)
endif()

pyish_add_library(pyhttpx httpx
    src/urls.cpp
    src/models.cpp
    src/transport.cpp
    src/client.cpp
    src/idna_tables.cpp
)

target_link_libraries(pyhttpx
    PUBLIC pyish pyasyncio
    PRIVATE pyurllib pyjson CURL::libcurl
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

pyish_module_extras()
