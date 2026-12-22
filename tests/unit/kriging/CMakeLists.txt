# Unit tests for kriging and spatial interpolation primitives (loki_core math).
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_spatialInterp
    SOURCES test_spatialInterp.cpp
    LIBS    loki_core
)
