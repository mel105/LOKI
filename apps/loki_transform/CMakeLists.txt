cmake_minimum_required(VERSION 3.25)

add_library(loki_transform_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_transform_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_transform_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_geodesy
        loki_core
)

target_compile_features(loki_transform_app_cmd PRIVATE cxx_std_20)

# Program loki_transform: a thin main() around loki::cmd::transform (also used by "loki transform").
add_executable(loki_transform_app
    main.cpp
)

target_link_libraries(loki_transform_app PRIVATE loki_transform_app_cmd)

set_target_properties(loki_transform_app PROPERTIES OUTPUT_NAME "loki_transform")
