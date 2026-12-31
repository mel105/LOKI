cmake_minimum_required(VERSION 3.25)

add_library(loki_deformation_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_deformation_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_deformation_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_geodesy
        loki_core
)

target_compile_features(loki_deformation_app_cmd PRIVATE cxx_std_20)

# Program loki_deformation: a thin main() around loki::cmd::deformation (also used by "loki deformation").
add_executable(loki_deformation_app
    main.cpp
)

target_link_libraries(loki_deformation_app PRIVATE loki_deformation_app_cmd)

set_target_properties(loki_deformation_app PROPERTIES OUTPUT_NAME "loki_deformation")
