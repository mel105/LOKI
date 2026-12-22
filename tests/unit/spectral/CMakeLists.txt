# Unit tests for loki_spectral.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_spectral
    SOURCES test_spectral.cpp
    LIBS    loki_spectral loki_core
)
