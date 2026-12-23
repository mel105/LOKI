cmake_minimum_required(VERSION 3.25)

add_library(loki_spatial_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_spatial_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_spatial_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_spatial
        loki_core
)

target_compile_features(loki_spatial_app_cmd PRIVATE cxx_std_20)

# Program loki_spatial: a thin main() around loki::cmd::spatial (also used by "loki spatial").
add_executable(loki_spatial_app
    main.cpp
)

target_link_libraries(loki_spatial_app PRIVATE loki_spatial_app_cmd)

set_target_properties(loki_spatial_app PROPERTIES OUTPUT_NAME "loki_spatial")
