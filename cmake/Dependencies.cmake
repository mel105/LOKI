# cmake/Dependencies.cmake
# ─────────────────────────────────────────────────────────────────────────────
# All third-party dependencies fetched via CMake FetchContent.
# No vendored source code in the repository.
#
# Dependency table:
#   Eigen3         3.4.0    Linear algebra, LSQ, SVD, Kalman
#   nlohmann_json  3.11.3   Configuration files (loki.json)
#   Catch2         3.5.2    Unit and integration tests
#   GeographicLib  2.2      Geodesics (C version, one source file, MIT licence)
#   ERFA           2.0.1    Time scales, Earth rotation and position of the Sun (IAU, BSD licence)
#   SGP4           2.27     Model of two-line elements (code of D. Vallado from python-sgp4, MIT licence)
# ─────────────────────────────────────────────────────────────────────────────

include(FetchContent)

# ── Eigen3 ────────────────────────────────────────────────────────────────────
FetchContent_Declare(
    Eigen3
    GIT_REPOSITORY https://gitlab.com/libeigen/eigen.git
    GIT_TAG        3.4.0
    GIT_SHALLOW    TRUE
)
# Eigen is header-only; disable its own tests to keep our build fast.
set(EIGEN_BUILD_DOC     OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING       OFF CACHE BOOL "" FORCE)
set(EIGEN_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(Eigen3)

# ── nlohmann_json ─────────────────────────────────────────────────────────────
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.11.3
    GIT_SHALLOW    TRUE
)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(nlohmann_json)

# ── GeographicLib (C version) ─────────────────────────────────────────────────
# Its own CMakeLists turns on -Werror, tests and documentation for the whole
# build, so only the sources are fetched (SOURCE_SUBDIR does not exist) and the
# single file is compiled here.
FetchContent_Declare(
    geographiclib_c
    GIT_REPOSITORY https://github.com/geographiclib/geographiclib-c.git
    GIT_TAG        v2.2
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  not-built-here
)
FetchContent_MakeAvailable(geographiclib_c)
add_library(geodesic STATIC ${geographiclib_c_SOURCE_DIR}/src/geodesic.c)
target_include_directories(geodesic SYSTEM PUBLIC ${geographiclib_c_SOURCE_DIR}/src)
target_compile_features(geodesic PRIVATE c_std_99)

# ── ERFA (Essential Routines for Fundamental Astronomy) ───────────────────────
# The project builds with Meson; its C files are compiled here. erfaversion.c needs
# its configuration and is not used, t_erfa_c*.c are its tests.
FetchContent_Declare(
    erfa
    GIT_REPOSITORY https://github.com/liberfa/erfa.git
    GIT_TAG        v2.0.1
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  not-built-here
)
FetchContent_MakeAvailable(erfa)
file(GLOB LOKI_ERFA_SOURCES ${erfa_SOURCE_DIR}/src/*.c)
list(FILTER LOKI_ERFA_SOURCES EXCLUDE REGEX "/(t_erfa_c.*|erfaversion)\\.c$")
add_library(erfa STATIC ${LOKI_ERFA_SOURCES})
target_include_directories(erfa SYSTEM PUBLIC ${erfa_SOURCE_DIR}/src)
target_compile_features(erfa PRIVATE c_std_99)

# ── SGP4 (satellites from two-line elements) ──────────────────────────────────
# The official C++ code of D. Vallado as distributed in the Python package sgp4.
FetchContent_Declare(
    sgp4
    URL      https://files.pythonhosted.org/packages/source/s/sgp4/sgp4-2.27.tar.gz
    URL_HASH SHA256=06d37247c6985739b707b8b39b6b83e06e8af783b2531e31965501ba983985f9
    SOURCE_SUBDIR not-built-here
)
FetchContent_MakeAvailable(sgp4)
add_library(sgp4 STATIC ${sgp4_SOURCE_DIR}/extension/SGP4.cpp)
target_include_directories(sgp4 SYSTEM PUBLIC ${sgp4_SOURCE_DIR}/extension)
target_compile_features(sgp4 PRIVATE cxx_std_17)
target_compile_options(sgp4 PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-w>)

# ── Catch2 (only when tests are enabled) ─────────────────────────────────────
if(LOKI_BUILD_TESTS)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.5.2
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(Catch2)
    # Make Catch2's CMake helpers (catch_discover_tests) available.
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
endif()
