# Unit tests for loki_evt.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_evt
    SOURCES test_evt.cpp
    LIBS    loki_evt loki_core
)
