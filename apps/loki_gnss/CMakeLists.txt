cmake_minimum_required(VERSION 3.25)

add_executable(loki_gnss_app main.cpp)

set_target_properties(loki_gnss_app PROPERTIES OUTPUT_NAME "loki_gnss")

target_link_libraries(loki_gnss_app
    PRIVATE
        loki_gnss
        loki_core
)

target_compile_features(loki_gnss_app PRIVATE cxx_std_20)

# Lets loki_gnss find tools/hatanaka/CRX2RNX in the source tree when the
# configured path and the workspace copy are missing.
target_compile_definitions(loki_gnss_app PRIVATE LOKI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
