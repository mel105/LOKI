cmake_minimum_required(VERSION 3.25)

add_library(loki_iono_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_iono_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_iono_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_gnss
        loki_core
)

target_compile_features(loki_iono_app_cmd PRIVATE cxx_std_20)

# Program loki_iono: a thin main() around loki::cmd::iono (also used by "loki iono").
add_executable(loki_iono_app
    main.cpp
)

target_link_libraries(loki_iono_app PRIVATE loki_iono_app_cmd)

set_target_properties(loki_iono_app PROPERTIES OUTPUT_NAME "loki_iono")
