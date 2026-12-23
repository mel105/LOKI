cmake_minimum_required(VERSION 3.25)

add_library(loki_gnss_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_gnss_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_gnss_app_cmd
    PRIVATE
        loki_gnss
        loki_core
)

target_compile_features(loki_gnss_app_cmd PRIVATE cxx_std_20)

# Lets loki_gnss find tools/hatanaka/CRX2RNX in the source tree when the
# configured path and the workspace copy are missing.
target_compile_definitions(loki_gnss_app_cmd PRIVATE LOKI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# Program loki_gnss: a thin main() around loki::cmd::gnss (also used by "loki gnss").
add_executable(loki_gnss_app
    main.cpp
)

target_link_libraries(loki_gnss_app PRIVATE loki_gnss_app_cmd)

set_target_properties(loki_gnss_app PROPERTIES OUTPUT_NAME "loki_gnss")
