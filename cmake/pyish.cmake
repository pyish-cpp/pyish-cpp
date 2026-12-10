# Helpers for pyish's CMake files.

# pyish_add_library(<target> <alias> <sources...>): a library of the type PYISH_SHARED asks
# for, with the alias pyish::<alias> that projects using pyish link to.
function(pyish_add_library target alias)
    if(PYISH_SHARED)
        add_library(${target} SHARED ${ARGN})
    else()
        add_library(${target} STATIC ${ARGN})
    endif()
    add_library(pyish::${alias} ALIAS ${target})
endfunction()

# pyish_module_extras(): a module's tests, examples and benchmarks, those that exist and are
# asked for (PYISH_BUILD_TESTS, PYISH_BUILD_EXAMPLES, PYISH_BUILD_BENCHMARKS).
macro(pyish_module_extras)
    if(PYISH_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
        add_subdirectory(tests)
    endif()
    if(PYISH_BUILD_EXAMPLES AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt)
        add_subdirectory(examples)
    endif()
    if(PYISH_BUILD_BENCHMARKS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/CMakeLists.txt)
        add_subdirectory(benchmarks)
    endif()
endmacro()
