# Unit tests for loki_arima.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_arima
    SOURCES test_arima.cpp
    LIBS    loki_arima loki_core
)
