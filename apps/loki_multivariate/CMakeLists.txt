cmake_minimum_required(VERSION 3.20)

# ----------------------------------------------------------------------------
# loki_multivariate -- multivariate time series analysis application
# ----------------------------------------------------------------------------

add_library(loki_multivariate_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_multivariate_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_multivariate_app_cmd
    PRIVATE loki::app
    PRIVATE loki::core
    PRIVATE loki::multivariate
    PRIVATE loki_compiler_options
)

# Program loki_multivariate: a thin main() around loki::cmd::multivariate (also used by "loki multivariate").
add_executable(loki_multivariate_app
    main.cpp
)

target_link_libraries(loki_multivariate_app PRIVATE loki_multivariate_app_cmd)

set_target_properties(loki_multivariate_app PROPERTIES OUTPUT_NAME "loki_multivariate")

install(TARGETS loki_multivariate_app RUNTIME DESTINATION bin)
