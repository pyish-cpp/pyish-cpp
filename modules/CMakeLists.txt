# The modules PYISH_MODULES asks for (all by default), with the modules they need.
set(pyish_all_modules collections itertools json time logging re unicodedata urllib zlib asyncio httpx
    subprocess connection shared_memory concurrent_futures)
set(pyish_needs_logging time)
set(pyish_needs_httpx asyncio urllib json)

if(PYISH_MODULES STREQUAL "all")
    set(pyish_wanted ${pyish_all_modules})
    set(pyish_explicit OFF)
else()
    set(pyish_wanted ${PYISH_MODULES})
    set(pyish_explicit ON)
endif()
foreach(module IN LISTS pyish_wanted)
    if(NOT module IN_LIST pyish_all_modules)
        message(FATAL_ERROR "PYISH_MODULES: no module named '${module}' (there are: ${pyish_all_modules})")
    endif()
    list(APPEND pyish_wanted ${pyish_needs_${module}})
endforeach()

# httpx needs libcurl: required if asked for by name, skipped (with a note) otherwise.
if("httpx" IN_LIST pyish_wanted)
    if(pyish_explicit)
        find_package(CURL 7.80 REQUIRED)
    else()
        find_package(CURL 7.80 QUIET)
        if(NOT CURL_FOUND)
            message(STATUS "pyish: libcurl 7.80+ not found; httpx is not built")
            list(REMOVE_ITEM pyish_wanted httpx)
        endif()
    endif()
endif()

foreach(module IN LISTS pyish_all_modules)  # in this order: a module after those it needs
    if(module IN_LIST pyish_wanted)
        add_subdirectory(${module})
    endif()
endforeach()
