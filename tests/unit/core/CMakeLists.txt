# Unit tests for loki_core.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_exceptions
    SOURCES test_exceptions.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_duration
    SOURCES test_duration.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_csvTable
    SOURCES test_csvTable.cpp
    LIBS    loki_core
)
