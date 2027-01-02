cmake_minimum_required(VERSION 3.25)

add_library(loki_tropo_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_tropo_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_tropo_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_gnss
        loki_core
)

target_compile_features(loki_tropo_app_cmd PRIVATE cxx_std_20)

# Program loki_tropo: a thin main() around loki::cmd::tropo (also used by "loki tropo").
add_executable(loki_tropo_app
    main.cpp
)

target_link_libraries(loki_tropo_app PRIVATE loki_tropo_app_cmd)

set_target_properties(loki_tropo_app PROPERTIES OUTPUT_NAME "loki_tropo")
