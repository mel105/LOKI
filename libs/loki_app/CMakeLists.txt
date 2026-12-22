cmake_minimum_required(VERSION 3.25)

# ----------------------------------------------------------------------------
# loki_app -- shared command-line layer of the programs in apps/
# (help, version, arguments, config, logger, output directories, data loading)
# ----------------------------------------------------------------------------

add_library(loki_app STATIC
    src/appRunner.cpp
)

target_include_directories(loki_app
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(loki_app
    PUBLIC  loki::core
    PRIVATE loki_compiler_options
)

add_library(loki::app ALIAS loki_app)
