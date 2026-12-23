cmake_minimum_required(VERSION 3.20)

# ----------------------------------------------------------------------------
# loki_homogeneity -- homogeneity analysis application
# ----------------------------------------------------------------------------

add_library(homogenization_cmd STATIC
    command.cpp
)

target_include_directories(homogenization_cmd PUBLIC ${CMAKE_SOURCE_DIR}/apps)

target_link_libraries(homogenization_cmd
    PRIVATE loki::app
    PRIVATE loki::core
    PRIVATE loki::homogeneity
    PRIVATE loki_compiler_options
)

# Program homogenization: a thin main() around loki::cmd::homogeneity (also used by "loki homogeneity").
add_executable(homogenization
    main.cpp
)

target_link_libraries(homogenization PRIVATE homogenization_cmd)

set_target_properties(homogenization PROPERTIES OUTPUT_NAME "homogenization")

install(TARGETS homogenization RUNTIME DESTINATION bin)
