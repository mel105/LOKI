cmake_minimum_required(VERSION 3.25)

add_library(loki_gnss_qc_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_gnss_qc_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_gnss_qc_app_cmd
    PRIVATE loki::app
    PRIVATE
        loki_gnss
        loki_core
)

target_compile_features(loki_gnss_qc_app_cmd PRIVATE cxx_std_20)

# Program loki_gnss_qc: a thin main() around loki::cmd::gnssQc (also used by "loki gnss_qc").
add_executable(loki_gnss_qc_app
    main.cpp
)

target_link_libraries(loki_gnss_qc_app PRIVATE loki_gnss_qc_app_cmd)

set_target_properties(loki_gnss_qc_app PROPERTIES OUTPUT_NAME "loki_gnss_qc")
