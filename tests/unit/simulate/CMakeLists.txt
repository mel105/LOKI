# Unit tests for loki_simulate.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_simulate
    SOURCES test_simulate.cpp
    LIBS    loki_simulate loki_arima loki_kalman loki_core
)
