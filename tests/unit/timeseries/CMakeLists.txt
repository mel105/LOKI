# Unit tests for loki_core (timeseries).
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_timeStamp
    SOURCES test_timeStamp.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_timeSeries
    SOURCES test_timeSeries.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_deseasonalizerRun
    SOURCES test_deseasonalizerRun.cpp
    LIBS    loki_core
)
