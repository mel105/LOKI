# Unit tests for loki_core (stats).
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_descriptive
    SOURCES test_descriptive.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_summarize
    SOURCES test_summarize.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_filter
    SOURCES test_filter.cpp
    LIBS    loki_core
)
