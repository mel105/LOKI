cmake_minimum_required(VERSION 3.25)

add_executable(loki_spectral_app
    main.cpp
)

target_include_directories(loki_spectral_app
    PRIVATE
        ${CMAKE_SOURCE_DIR}/libs/loki_core/include
        ${CMAKE_SOURCE_DIR}/libs/loki_spectral/include
)

target_link_libraries(loki_spectral_app
    PRIVATE loki::app
    PRIVATE
        loki_core
        loki_spectral
)

set_target_properties(loki_spectral_app PROPERTIES
    OUTPUT_NAME           "loki_spectral"
    CXX_STANDARD          20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS        OFF
)

target_compile_options(loki_spectral_app
    PRIVATE
        -Wall -Wextra -Wpedantic
)
