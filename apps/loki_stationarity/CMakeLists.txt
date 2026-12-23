cmake_minimum_required(VERSION 3.25)

add_library(loki_stationarity_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_stationarity_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)

target_include_directories(loki_stationarity_app_cmd
    PRIVATE
        ${CMAKE_SOURCE_DIR}/libs/loki_core/include
        ${CMAKE_SOURCE_DIR}/libs/loki_stationarity/include
)

target_link_libraries(loki_stationarity_app_cmd
    PRIVATE
        loki_core
        loki_stationarity
        loki::app
)

set_target_properties(loki_stationarity_app_cmd PROPERTIES
    CXX_STANDARD          20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS        OFF
)

target_compile_options(loki_stationarity_app_cmd
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# Program loki_stationarity: a thin main() around loki::cmd::stationarity (also used by "loki stationarity").
add_executable(loki_stationarity_app
    main.cpp
)

target_link_libraries(loki_stationarity_app PRIVATE loki_stationarity_app_cmd)

set_target_properties(loki_stationarity_app PROPERTIES OUTPUT_NAME "loki_stationarity")
