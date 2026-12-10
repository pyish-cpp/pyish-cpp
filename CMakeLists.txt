cmake_minimum_required(VERSION 3.20)
project(pyish C CXX)

# pyish is the top-level project, or a subproject of another (add_subdirectory, FetchContent,
# ExternalProject); as a subproject it builds only its libraries unless asked for more, and
# leaves the build type and the C++ standard to the parent.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(PYISH_TOP_LEVEL ON)
else()
    set(PYISH_TOP_LEVEL OFF)
endif()

option(PYISH_BUILD_TESTS "Build pyish's tests (and fetch GoogleTest)" ${PYISH_TOP_LEVEL})
option(PYISH_BUILD_EXAMPLES "Build the documents' examples (checked by tests)" ${PYISH_TOP_LEVEL})
option(PYISH_BUILD_BENCHMARKS "Build pyish's benchmarks" ${PYISH_TOP_LEVEL})
# Shared libraries at the top level; static ones in a parent's build, unless the parent sets
# BUILD_SHARED_LIBS (static libraries are position-independent if CMAKE_POSITION_INDEPENDENT_CODE is).
if(DEFINED BUILD_SHARED_LIBS)
    set(pyish_shared_default ${BUILD_SHARED_LIBS})
else()
    set(pyish_shared_default ${PYISH_TOP_LEVEL})
endif()
option(PYISH_SHARED "Build pyish's libraries as shared libraries" ${pyish_shared_default})
set(PYISH_MODULES "all" CACHE STRING
    "The modules to build: all, or a list (logging;json); the modules they need are added")

if(PYISH_TOP_LEVEL)
    # Default to an optimized build; an unset build type compiles with no optimization.
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()
# Either way, pyish's targets need C++20: the core target requires it of all that link to it.

include(${PROJECT_SOURCE_DIR}/cmake/pyish.cmake)

if(PYISH_BUILD_TESTS)
    enable_testing()
    include(FetchContent)
    FetchContent_Declare(
        GoogleTest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG release-1.12.1
    )
    FetchContent_MakeAvailable(GoogleTest)
elseif(PYISH_BUILD_EXAMPLES)
    enable_testing()  # the examples are checked by tests that need no GoogleTest
endif()

add_subdirectory(src)
add_subdirectory(modules)

if(PYISH_BUILD_TESTS OR PYISH_BUILD_EXAMPLES OR PYISH_BUILD_BENCHMARKS)
    add_subdirectory(tests)
endif()

# Optional: Code coverage (Linux only)
option(COVERAGE "Enable code coverage" OFF)
if(COVERAGE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(--coverage -g -O0)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --coverage")
    add_custom_target(
        coverage
        COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
        COMMAND lcov --capture --directory . --output-file coverage.info
        COMMAND genhtml coverage.info --output-directory coverage_report
        WORKING_DIRECTORY ${PROJECT_BINARY_DIR}
    )
endif()
