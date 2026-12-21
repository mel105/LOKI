# Unit tests for loki_multivariate.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_multivariate
    SOURCES test_multivariate.cpp
    LIBS    loki_multivariate loki_core
)
