cmake_minimum_required(VERSION 3.20)

# ----------------------------------------------------------------------------
# loki_filter -- signal filtering application
# ----------------------------------------------------------------------------

add_library(loki_filter_app_cmd STATIC
    command.cpp
)

target_include_directories(loki_filter_app_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)


target_link_libraries(loki_filter_app_cmd
    PRIVATE loki::app
    PRIVATE loki::core
    PRIVATE loki::filter
    PRIVATE loki_compiler_options
)

# Program loki_filter: a thin main() around loki::cmd::filter (also used by "loki filter").
add_executable(loki_filter_app
    main.cpp
)

target_link_libraries(loki_filter_app PRIVATE loki_filter_app_cmd)

set_target_properties(loki_filter_app PROPERTIES OUTPUT_NAME "loki_filter")

install(TARGETS loki_filter_app RUNTIME DESTINATION bin)
