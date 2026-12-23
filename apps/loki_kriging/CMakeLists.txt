cmake_minimum_required(VERSION 3.25)

add_library(loki_kriging_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_kriging_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_kriging_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_kriging
        loki_core
)

target_compile_features(loki_kriging_app_cmd PRIVATE cxx_std_20)

# Program loki_kriging: a thin main() around loki::cmd::kriging (also used by "loki kriging").
add_executable(loki_kriging_app
    main.cpp
)

target_link_libraries(loki_kriging_app PRIVATE loki_kriging_app_cmd)

set_target_properties(loki_kriging_app PROPERTIES OUTPUT_NAME "loki_kriging")
