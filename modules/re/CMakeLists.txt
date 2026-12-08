# Python's re module, matching with PCRE2.

# PCRE2, pinned: the translation in src/translate.cpp is tested against this version's
# behaviour. It is built as a static, position-independent library with its symbols hidden,
# so it lives inside libpyish-re (one copy, shared by every process that loads it) and cannot
# clash with another PCRE2 in the same process.
include(FetchContent)
# PCRE2's CMakeLists declares these with set(... CACHE ...), which under the policies it asks
# for discards plain variables, so they are set as cache entries (they concern only PCRE2).
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(PCRE2_BUILD_PCRE2_8 ON CACHE BOOL "" FORCE)
set(PCRE2_BUILD_PCRE2_16 OFF CACHE BOOL "" FORCE)
set(PCRE2_BUILD_PCRE2_32 OFF CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_JIT ON CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_UNICODE ON CACHE BOOL "" FORCE)
set(PCRE2_LINK_SIZE 4 CACHE STRING "" FORCE)  # Python-exact classes make large compiled patterns
set(PCRE2_STATIC_PIC ON CACHE BOOL "" FORCE)
set(PCRE2_BUILD_PCRE2GREP OFF CACHE BOOL "" FORCE)
set(PCRE2_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PCRE2_SHOW_REPORT OFF CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_LIBBZ2 OFF CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_LIBZ OFF CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_LIBEDIT OFF CACHE BOOL "" FORCE)
set(PCRE2_SUPPORT_LIBREADLINE OFF CACHE BOOL "" FORCE)
set(CMAKE_C_VISIBILITY_PRESET hidden)
FetchContent_Declare(
    pcre2
    URL https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.49/pcre2-10.49.tar.gz
    URL_HASH SHA256=929f0b20e62879252a15886b06c89f1edef61a363cbd5826fb041080a5e557ae
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(pcre2)

add_library(pyre SHARED
    src/re.cpp
    src/translate.cpp
    src/re_tables.cpp
)

target_link_libraries(pyre PUBLIC pyish PRIVATE pcre2-8-static)

# PCRE2 marks its API visibility("default"), so hide it again at link time.
if(APPLE)
    target_link_options(pyre PRIVATE "LINKER:-unexported_symbol,_pcre2_*")
elseif(UNIX)
    target_link_options(pyre PRIVATE "LINKER:--exclude-libs,ALL")
endif()

# The header is <pyish/re.h>.
target_include_directories(pyre
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set_target_properties(pyre PROPERTIES
    OUTPUT_NAME "pyish-re"
)

install(TARGETS pyre
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(FILES include/pyish/re.h
    DESTINATION include/pyish
)

add_subdirectory(tests)
add_subdirectory(examples)
add_subdirectory(benchmarks)
