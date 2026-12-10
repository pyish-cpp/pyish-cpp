add_executable(json_benchmarks
    json.b.cpp
)

target_link_libraries(json_benchmarks PRIVATE
    pyjson
)

add_executable(json_profile_load
    json_profile_load.cpp
)

target_link_libraries(json_profile_load PRIVATE
    pyjson
)

add_executable(json_profile_dump
    json_profile_dump.cpp
)

target_link_libraries(json_profile_dump PRIVATE
    pyjson
)
