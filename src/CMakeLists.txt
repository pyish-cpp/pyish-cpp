# The pyish core: mostly header-only, plus the Unicode tables and the code that reads them,
# float(str), io (files, print, input) and the OS helpers it shares with modules, compiled once
# here instead of in every file that includes pyish.h.
pyish_add_library(pyish core
    unicode.cpp
    unicode_tables.cpp
    io.cpp
    os.cpp
    float_parse.cpp
    str_format.cpp
)
target_include_directories(pyish PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../include)
target_compile_features(pyish PUBLIC cxx_std_20)

install(TARGETS pyish
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)
