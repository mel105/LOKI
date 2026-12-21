# Unit tests for loki_qc.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_qc
    SOURCES test_qc.cpp
    LIBS    loki_qc loki_outlier loki_core
)
