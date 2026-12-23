cmake_minimum_required(VERSION 3.25)

add_library(loki_evt_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_evt_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_evt_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_evt
        loki_core
)

target_compile_features(loki_evt_app_cmd PRIVATE cxx_std_20)

# Program loki_evt: a thin main() around loki::cmd::evt (also used by "loki evt").
add_executable(loki_evt_app
    main.cpp
)

target_link_libraries(loki_evt_app PRIVATE loki_evt_app_cmd)

set_target_properties(loki_evt_app PROPERTIES OUTPUT_NAME "loki_evt")
