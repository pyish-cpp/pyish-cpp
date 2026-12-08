add_library(pylogging SHARED
    src/logging.cpp
    src/config.cpp
)

target_link_libraries(pylogging PUBLIC pytime)

target_include_directories(pylogging
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pylogging PROPERTIES
    OUTPUT_NAME "pyish-logging"
)

install(TARGETS pylogging
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/logging.h
    DESTINATION include/pyish
)

add_subdirectory(tests)

add_subdirectory(benchmarks)

add_subdirectory(examples)
