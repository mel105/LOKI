# Unit tests for loki_ssa.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_ssa
    SOURCES test_ssa.cpp
    LIBS    loki_ssa loki_core
)
