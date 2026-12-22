cmake_minimum_required(VERSION 3.20)

# =============================================================================
# tests/CMakeLists.txt
#
# Registers all Catch2 unit tests for the LOKI project.
# Enabled when cmake option LOKI_BUILD_TESTS=ON (default: ON in debug preset).
# =============================================================================

# Catch2 is fetched by the top-level Dependencies.cmake.
# It must be available before this file is processed.
# find_package(Catch2 3 REQUIRED)

include(CTest)
include(Catch)   # provides catch_discover_tests()

# =============================================================================
# Helper macro: loki_add_test_exe
#
# Creates a test executable from one or more source files, links it against
# the requested LOKI libraries and Catch2, then auto-registers all TEST_CASE
# macros found in the sources via catch_discover_tests().
#
# Usage:
#   loki_add_test_exe(
#     NAME    <target-name>
#     SOURCES <file1.cpp> [file2.cpp ...]
#     LIBS    <lib1> [lib2 ...]
#   )
# =============================================================================
macro(loki_add_test_exe)
    cmake_parse_arguments(ARG "" "NAME" "SOURCES;LIBS" ${ARGN})

    add_executable(${ARG_NAME} ${ARG_SOURCES})

    target_link_libraries(${ARG_NAME}
        PRIVATE
            ${ARG_LIBS}
            Catch2::Catch2WithMain
    )

    # Make project headers available without install step
    target_include_directories(${ARG_NAME}
        PRIVATE
            ${CMAKE_SOURCE_DIR}/libs/loki_core/include
            ${CMAKE_SOURCE_DIR}/tests/common
    )

    catch_discover_tests(${ARG_NAME}
        DISCOVERY_MODE PRE_TEST
    )
endmacro()

# =============================================================================
# Unit tests -- one CMakeLists.txt per module in tests/unit/<module>/
# =============================================================================

add_subdirectory(unit/core)
add_subdirectory(unit/app)
add_subdirectory(unit/timeseries)
add_subdirectory(unit/stats)
add_subdirectory(unit/math)
add_subdirectory(unit/outlier)
add_subdirectory(unit/homogeneity)
add_subdirectory(unit/filter)
add_subdirectory(unit/regression)
add_subdirectory(unit/stationarity)
add_subdirectory(unit/arima)
add_subdirectory(unit/spectral)
add_subdirectory(unit/kalman)
add_subdirectory(unit/geodesy)
add_subdirectory(unit/ssa)
add_subdirectory(unit/decomposition)
add_subdirectory(unit/evt)
add_subdirectory(unit/simulate)
add_subdirectory(unit/multivariate)
add_subdirectory(unit/clustering)
add_subdirectory(unit/qc)
add_subdirectory(unit/kriging)
add_subdirectory(unit/gnss)

# =============================================================================
# End-to-end tests -- every program on the sample data in samples/
# =============================================================================

add_subdirectory(e2e)
