# Unit tests for loki_kalman.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_kalmanFilter
    SOURCES test_kalmanFilter.cpp
    LIBS    loki_kalman loki_core
)
