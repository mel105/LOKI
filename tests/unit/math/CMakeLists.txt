# Unit tests for loki_core (math).
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_math
    SOURCES test_math.cpp
    LIBS    loki_core
)
