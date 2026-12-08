add_library(json SHARED
    src/json.cpp
    third_party/yyjson/yyjson.c
)

target_link_libraries(json PUBLIC pyish)

target_include_directories(json
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/yyjson
)

set_target_properties(json PROPERTIES
    OUTPUT_NAME "pyish-json"
)

install(TARGETS json
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/json.h
    DESTINATION include/pyish
)

add_subdirectory(tests)
add_subdirectory(benchmarks)

add_subdirectory(examples)
