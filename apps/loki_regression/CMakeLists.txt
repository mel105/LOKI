cmake_minimum_required(VERSION 3.20)

# ----------------------------------------------------------------------------
# loki_regression -- regression analysis application
# ----------------------------------------------------------------------------

add_library(loki_regression_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_regression_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_regression_app_cmd
    PRIVATE loki::core
    PRIVATE loki::regression
    PRIVATE loki::app
    PRIVATE loki_compiler_options
)

# Program loki_regression: a thin main() around loki::cmd::regression (also used by "loki regression").
add_executable(loki_regression_app
    main.cpp
)

target_link_libraries(loki_regression_app PRIVATE loki_regression_app_cmd)

set_target_properties(loki_regression_app PROPERTIES OUTPUT_NAME "loki_regression")

install(TARGETS loki_regression_app RUNTIME DESTINATION bin)
