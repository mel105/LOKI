cmake_minimum_required(VERSION 3.25)

add_library(loki_spline_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_spline_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_spline_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_spline
        loki_core
)

target_compile_features(loki_spline_app_cmd PRIVATE cxx_std_20)

# Program loki_spline: a thin main() around loki::cmd::spline (also used by "loki spline").
add_executable(loki_spline_app
    main.cpp
)

target_link_libraries(loki_spline_app PRIVATE loki_spline_app_cmd)

set_target_properties(loki_spline_app PROPERTIES OUTPUT_NAME "loki_spline")
