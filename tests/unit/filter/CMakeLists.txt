# Unit tests for loki_filter.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_filters
    SOURCES test_filters.cpp
    LIBS    loki_filter loki_core
)
