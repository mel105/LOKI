# Unit tests for loki_clustering.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_clustering
    SOURCES test_clustering.cpp
    LIBS    loki_clustering loki_core
)
