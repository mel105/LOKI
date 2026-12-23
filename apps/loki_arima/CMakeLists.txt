cmake_minimum_required(VERSION 3.25)

add_library(loki_arima_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_arima_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)

target_include_directories(loki_arima_app_cmd
    PRIVATE
        ${CMAKE_SOURCE_DIR}/libs/loki_core/include
        ${CMAKE_SOURCE_DIR}/libs/loki_stationarity/include
        ${CMAKE_SOURCE_DIR}/libs/loki_arima/include
)

target_link_libraries(loki_arima_app_cmd
    PRIVATE
        loki_core
        loki_stationarity
        loki_arima
        loki::app
)

set_target_properties(loki_arima_app_cmd PROPERTIES
    CXX_STANDARD          20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS        OFF
)

target_compile_options(loki_arima_app_cmd
    PRIVATE
        -Wall -Wextra -Wpedantic
)

# Program loki_arima: a thin main() around loki::cmd::arima (also used by "loki arima").
add_executable(loki_arima_app
    main.cpp
)

target_link_libraries(loki_arima_app PRIVATE loki_arima_app_cmd)

set_target_properties(loki_arima_app PROPERTIES OUTPUT_NAME "loki_arima")
