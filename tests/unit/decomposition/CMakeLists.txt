# Unit tests for loki_decomposition.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_decomposition
    SOURCES test_decomposition.cpp
    LIBS    loki_decomposition loki_core
)
