pyish_add_library(pyjson json
    src/json.cpp
    third_party/yyjson/yyjson.c
)

target_link_libraries(pyjson PUBLIC pyish)

target_include_directories(pyjson
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/yyjson
)

set_target_properties(pyjson PROPERTIES
    OUTPUT_NAME "pyish-json"
)

install(TARGETS pyjson
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/json.h
    DESTINATION include/pyish
)

pyish_module_extras()
