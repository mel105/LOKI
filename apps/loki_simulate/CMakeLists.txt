cmake_minimum_required(VERSION 3.25)

add_library(loki_simulate_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_simulate_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_simulate_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_simulate
        loki_core
)

target_compile_features(loki_simulate_app_cmd PRIVATE cxx_std_20)

# Program loki_simulate: a thin main() around loki::cmd::simulate (also used by "loki simulate").
add_executable(loki_simulate_app
    main.cpp
)

target_link_libraries(loki_simulate_app PRIVATE loki_simulate_app_cmd)

set_target_properties(loki_simulate_app PROPERTIES OUTPUT_NAME "loki_simulate")
