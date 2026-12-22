# Unit tests for loki_app.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_appRunner
    SOURCES test_appRunner.cpp
    LIBS    loki_app
)
