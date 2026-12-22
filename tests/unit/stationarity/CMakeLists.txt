# Unit tests for loki_stationarity.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_stationarity
    SOURCES test_stationarity.cpp
    LIBS    loki_stationarity loki_core
)
